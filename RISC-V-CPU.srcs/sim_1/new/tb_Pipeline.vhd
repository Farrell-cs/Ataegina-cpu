library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;
use work.Constants.ALL;

entity tb_Pipeline is
end entity tb_Pipeline;

architecture Behavioral of tb_Pipeline is
    constant CLK_PERIOD : time := 8 ns; -- 125 MHz input clock

    signal clk           : std_logic := '0';
    signal rst           : std_logic := '1';
    signal btn           : std_logic_vector(2 downto 0) := "000";
    signal uart_rx       : std_logic := '1';
    signal led           : std_logic_vector(3 downto 0);
    signal hdmi_clk_p    : std_logic;
    signal hdmi_clk_n    : std_logic;
    signal hdmi_data_p   : std_logic_vector(2 downto 0);
    signal hdmi_data_n   : std_logic_vector(2 downto 0);

    signal cpu_clk_o     : std_logic;
    signal cpu_rst_o     : std_logic;
    signal m_axi_awaddr  : std_logic_vector(31 downto 0);
    signal m_axi_awlen   : std_logic_vector(7 downto 0);
    signal m_axi_awsize  : std_logic_vector(2 downto 0);
    signal m_axi_awburst : std_logic_vector(1 downto 0);
    signal m_axi_awvalid : std_logic;
    signal m_axi_awready : std_logic := '0';
    signal m_axi_wdata   : std_logic_vector(31 downto 0);
    signal m_axi_wstrb   : std_logic_vector(3 downto 0);
    signal m_axi_wlast   : std_logic;
    signal m_axi_wvalid  : std_logic;
    signal m_axi_wready  : std_logic := '0';
    signal m_axi_bresp   : std_logic_vector(1 downto 0) := "00";
    signal m_axi_bvalid  : std_logic := '0';
    signal m_axi_bready  : std_logic;
    signal m_axi_araddr  : std_logic_vector(31 downto 0);
    signal m_axi_arlen   : std_logic_vector(7 downto 0);
    signal m_axi_arsize  : std_logic_vector(2 downto 0);
    signal m_axi_arburst : std_logic_vector(1 downto 0);
    signal m_axi_arvalid : std_logic;
    signal m_axi_arready : std_logic := '0';
    signal m_axi_rdata   : std_logic_vector(31 downto 0) := (others => '0');
    signal m_axi_rresp   : std_logic_vector(1 downto 0) := "00";
    signal m_axi_rlast   : std_logic := '1';
    signal m_axi_rvalid  : std_logic := '0';
    signal m_axi_rready  : std_logic;

    -- 64-word DDR3 model (0x1000_0000 .. 0x1000_00FC)
    --   Words 0..15  (0x1000_0000..0x1000_003C): test results + DONE marker
    --   Words 16..63 (0x1000_0040..0x1000_00FC): DDR3 code/data area for I-Cache & D-Cache testing
    type mem_t is array (0 to 63) of std_logic_vector(31 downto 0);
    signal ddr_results : mem_t := (others => (others => '0'));
    signal done_flag   : std_logic := '0';
    signal sim_done    : boolean := false;
    signal rd_active   : std_logic := '0';
    signal rd_base_idx : integer range 0 to 63 := 0;
    signal rd_beat     : integer range 0 to 255 := 0;
    signal rd_len      : integer range 0 to 255 := 0;
begin

    clk <= not clk after CLK_PERIOD / 2 when not sim_done else '0';

    dut: entity work.CPU_Top
        generic map(
            IMEM_WORDS => 1024,
            DMEM_WORDS => 1024
        )
        port map(
            clk           => clk,
            rst           => rst,
            btn           => btn,
            uart_rx       => uart_rx,
            led           => led,
            hdmi_clk_p    => hdmi_clk_p,
            hdmi_clk_n    => hdmi_clk_n,
            hdmi_data_p   => hdmi_data_p,
            hdmi_data_n   => hdmi_data_n,
            cpu_clk_o     => cpu_clk_o,
            cpu_rst_o     => cpu_rst_o,
            m_axi_awaddr  => m_axi_awaddr,
            m_axi_awlen   => m_axi_awlen,
            m_axi_awsize  => m_axi_awsize,
            m_axi_awburst => m_axi_awburst,
            m_axi_awvalid => m_axi_awvalid,
            m_axi_awready => m_axi_awready,
            m_axi_wdata   => m_axi_wdata,
            m_axi_wstrb   => m_axi_wstrb,
            m_axi_wlast   => m_axi_wlast,
            m_axi_wvalid  => m_axi_wvalid,
            m_axi_wready  => m_axi_wready,
            m_axi_bresp   => m_axi_bresp,
            m_axi_bvalid  => m_axi_bvalid,
            m_axi_bready  => m_axi_bready,
            m_axi_araddr  => m_axi_araddr,
            m_axi_arlen   => m_axi_arlen,
            m_axi_arsize  => m_axi_arsize,
            m_axi_arburst => m_axi_arburst,
            m_axi_arvalid => m_axi_arvalid,
            m_axi_arready => m_axi_arready,
            m_axi_rdata   => m_axi_rdata,
            m_axi_rresp   => m_axi_rresp,
            m_axi_rlast   => m_axi_rlast,
            m_axi_rvalid  => m_axi_rvalid,
            m_axi_rready  => m_axi_rready
        );

    -- AXI4 Slave responder with 4-beat burst read support for 0x1000_0000..0x1000_00FC
    process(cpu_clk_o)
        variable idx : integer;
        variable tmp : std_logic_vector(31 downto 0);
    begin
        if rising_edge(cpu_clk_o) then
            if cpu_rst_o = '1' then
                m_axi_awready <= '0';
                m_axi_wready  <= '0';
                m_axi_bvalid  <= '0';
                m_axi_arready <= '0';
                m_axi_rvalid  <= '0';
                m_axi_rlast   <= '0';
                rd_active     <= '0';
                rd_beat       <= 0;
                rd_len        <= 0;
                done_flag     <= '0';
            else
                -- Write channel (respects wstrb)
                if m_axi_awvalid = '1' and m_axi_wvalid = '1' and m_axi_bvalid = '0' then
                    m_axi_awready <= '1';
                    m_axi_wready  <= '1';
                    idx := to_integer(unsigned(m_axi_awaddr(7 downto 2)));
                    tmp := ddr_results(idx);
                    if m_axi_wstrb(0) = '1' then tmp(7 downto 0)   := m_axi_wdata(7 downto 0);   end if;
                    if m_axi_wstrb(1) = '1' then tmp(15 downto 8)  := m_axi_wdata(15 downto 8);  end if;
                    if m_axi_wstrb(2) = '1' then tmp(23 downto 16) := m_axi_wdata(23 downto 16); end if;
                    if m_axi_wstrb(3) = '1' then tmp(31 downto 24) := m_axi_wdata(31 downto 24); end if;
                    ddr_results(idx) <= tmp;
                    if idx = 15 and tmp = X"DEADBEEF" then
                        done_flag <= '1';
                    end if;
                    m_axi_bvalid <= '1';
                else
                    m_axi_awready <= '0';
                    m_axi_wready  <= '0';
                    if m_axi_bvalid = '1' and m_axi_bready = '1' then
                        m_axi_bvalid <= '0';
                    end if;
                end if;

                -- Read channel (supports multi-beat INCR bursts)
                if rd_active = '0' then
                    if m_axi_arvalid = '1' then
                        m_axi_arready <= '1';
                        idx := to_integer(unsigned(m_axi_araddr(7 downto 2)));
                        rd_base_idx   <= idx;
                        rd_len        <= to_integer(unsigned(m_axi_arlen));
                        rd_beat       <= 0;
                        rd_active     <= '1';
                        m_axi_rdata   <= ddr_results(idx);
                        m_axi_rvalid  <= '1';
                        if unsigned(m_axi_arlen) = 0 then
                            m_axi_rlast <= '1';
                        else
                            m_axi_rlast <= '0';
                        end if;
                    else
                        m_axi_arready <= '0';
                    end if;
                else
                    m_axi_arready <= '0';
                    if m_axi_rvalid = '1' and m_axi_rready = '1' then
                        if rd_beat = rd_len then
                            m_axi_rvalid <= '0';
                            m_axi_rlast  <= '0';
                            rd_active    <= '0';
                        else
                            rd_beat <= rd_beat + 1;
                            m_axi_rdata <= ddr_results((rd_base_idx + rd_beat + 1) mod 64);
                            if rd_beat + 1 = rd_len then
                                m_axi_rlast <= '1';
                            else
                                m_axi_rlast <= '0';
                            end if;
                        end if;
                    end if;
                end if;
            end if;
        end if;
    end process;

    -- Stimulus and verification
    process
    begin
        rst <= '1';
        wait for 200 ns;
        rst <= '0';

        wait until done_flag = '1' for 200 us;
        assert done_flag = '1'
            report "TIMEOUT: Pipeline hazard test program did not reach DONE marker!"
            severity failure;

        -- Test 0: MEM -> EX forwarding (5 + 5 = 10)
        assert ddr_results(0) = X"0000000A"
            report "FAIL Test 0 (MEM->EX): expected 10, got " & integer'image(to_integer(signed(ddr_results(0))))
            severity failure;

        -- Test 1: WB -> EX forwarding (7 + 7 = 14)
        assert ddr_results(1) = X"0000000E"
            report "FAIL Test 1 (WB->EX): expected 14, got " & integer'image(to_integer(signed(ddr_results(1))))
            severity failure;

        -- Test 2: Double-hazard priority (MEM must beat WB -> 2, not 1)
        assert ddr_results(2) = X"00000002"
            report "FAIL Test 2 (Double-hazard priority): expected 2, got " & integer'image(to_integer(signed(ddr_results(2))))
            severity failure;

        -- Test 3: WB -> ID register bypass (9 + 0 = 9)
        assert ddr_results(3) = X"00000009"
            report "FAIL Test 3 (WB->ID bypass): expected 9, got " & integer'image(to_integer(signed(ddr_results(3))))
            severity failure;

        -- Test 4: Load-use stall (lw 42; add x, x -> 84)
        assert ddr_results(4) = X"00000054"
            report "FAIL Test 4 (Load-use stall): expected 84, got " & integer'image(to_integer(signed(ddr_results(4))))
            severity failure;

        -- Test 5: Taken branch flush (wrong-path instructions must not execute -> 11)
        assert ddr_results(5) = X"0000000B"
            report "FAIL Test 5 (Branch flush): expected 11, got " & integer'image(to_integer(signed(ddr_results(5))))
            severity failure;

        -- Test 6: JAL/JALR subroutine call + link register forwarding + return -> 33
        assert ddr_results(6) = X"00000021"
            report "FAIL Test 6 (JAL/JALR): expected 33, got " & integer'image(to_integer(signed(ddr_results(6))))
            severity failure;

        -- Test 7: RV32M MUL + DIV back-to-back with forwarding (100 / 7 = 14, 14 * 3 = 42)
        assert ddr_results(7) = X"0000002A"
            report "FAIL Test 7 (DIV+MUL forwarding): expected 42, got " & integer'image(to_integer(signed(ddr_results(7))))
            severity failure;

        -- Test 8 (optional when DDR3 code test is present): DDR3 I-Cache + D-Cache loop sum(1..10) = 55
        if ddr_results(8) /= X"00000000" then
            assert ddr_results(8) = X"00000037"
                report "FAIL Test 8 (DDR3 I-Cache/D-Cache execution): expected 55, got " & integer'image(to_integer(signed(ddr_results(8))))
                severity failure;
            report "Test 8 (DDR3 I-Cache + D-Cache execution) PASSED (sum=55)!" severity note;
        end if;

        report "ALL PIPELINE HAZARD & CACHE TESTS PASSED SUCCESSFULLY!" severity note;
        sim_done <= true;
        std.env.stop;
        wait;
    end process;

end Behavioral;

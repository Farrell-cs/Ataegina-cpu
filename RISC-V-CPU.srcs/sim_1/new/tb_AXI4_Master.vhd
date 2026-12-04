library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;
use work.Constants.ALL;

entity tb_AXI4_Master is
end entity tb_AXI4_Master;

architecture sim of tb_AXI4_Master is
    constant CLK_PERIOD : time := 10 ns;

    signal clk           : std_logic := '0';
    signal rst           : std_logic := '1';
    signal ifetch_advance: std_logic := '1';
    signal dmem_advance  : std_logic := '1';
    signal ifetch_req    : std_logic := '0';
    signal ifetch_addr   : std_logic_vector(31 downto 0) := (others => '0');
    signal ifetch_data   : std_logic_vector(31 downto 0);
    signal dmem_req      : std_logic := '0';
    signal dmem_we       : std_logic := '0';
    signal dmem_funct3   : std_logic_vector(2 downto 0) := F3_WORD;
    signal dmem_addr     : std_logic_vector(31 downto 0) := (others => '0');
    signal dmem_wdata    : std_logic_vector(31 downto 0) := (others => '0');
    signal dmem_rdata    : std_logic_vector(31 downto 0);
    signal stall         : std_logic;

    signal awaddr        : std_logic_vector(31 downto 0);
    signal awlen         : std_logic_vector(7 downto 0);
    signal awsize        : std_logic_vector(2 downto 0);
    signal awburst       : std_logic_vector(1 downto 0);
    signal awvalid       : std_logic;
    signal awready       : std_logic := '0';
    signal wdata         : std_logic_vector(31 downto 0);
    signal wstrb         : std_logic_vector(3 downto 0);
    signal wlast         : std_logic;
    signal wvalid        : std_logic;
    signal wready        : std_logic := '0';
    signal bresp         : std_logic_vector(1 downto 0) := "00";
    signal bvalid        : std_logic := '0';
    signal bready        : std_logic;
    signal araddr        : std_logic_vector(31 downto 0);
    signal arlen         : std_logic_vector(7 downto 0);
    signal arsize        : std_logic_vector(2 downto 0);
    signal arburst       : std_logic_vector(1 downto 0);
    signal arvalid       : std_logic;
    signal arready       : std_logic := '0';
    signal rdata         : std_logic_vector(31 downto 0) := (others => '0');
    signal rresp         : std_logic_vector(1 downto 0) := "00";
    signal rlast         : std_logic := '1';
    signal rvalid        : std_logic := '0';
    signal rready        : std_logic;

    -- 32-word AXI slave memory model:
    --   bank 0 (indices 0..15)  = 0x1000_0000 .. 0x1000_003C (tag 0)
    --   bank 1 (indices 16..31) = 0x1000_4000 .. 0x1000_403C (tag 1, aliases same cache index!)
    type mem_t is array (0 to 31) of std_logic_vector(31 downto 0);
    signal slave_mem    : mem_t := (others => (others => '0'));
    signal axi_ar_count : integer := 0;
    signal axi_aw_count : integer := 0;
begin

    clk <= not clk after CLK_PERIOD / 2;

    uut: entity work.AXI4_Master
        port map(
            clk            => clk,
            rst            => rst,
            ifetch_advance => ifetch_advance,
            dmem_advance   => dmem_advance,
            ifetch_req     => ifetch_req,
            ifetch_addr   => ifetch_addr,
            ifetch_data   => ifetch_data,
            dmem_req      => dmem_req,
            dmem_we       => dmem_we,
            dmem_funct3   => dmem_funct3,
            dmem_addr     => dmem_addr,
            dmem_wdata    => dmem_wdata,
            dmem_rdata    => dmem_rdata,
            stall         => stall,
            m_axi_awaddr  => awaddr,
            m_axi_awlen   => awlen,
            m_axi_awsize  => awsize,
            m_axi_awburst => awburst,
            m_axi_awvalid => awvalid,
            m_axi_awready => awready,
            m_axi_wdata   => wdata,
            m_axi_wstrb   => wstrb,
            m_axi_wlast   => wlast,
            m_axi_wvalid  => wvalid,
            m_axi_wready  => wready,
            m_axi_bresp   => bresp,
            m_axi_bvalid  => bvalid,
            m_axi_bready  => bready,
            m_axi_araddr  => araddr,
            m_axi_arlen   => arlen,
            m_axi_arsize  => arsize,
            m_axi_arburst => arburst,
            m_axi_arvalid => arvalid,
            m_axi_arready => arready,
            m_axi_rdata   => rdata,
            m_axi_rresp   => rresp,
            m_axi_rlast   => rlast,
            m_axi_rvalid  => rvalid,
            m_axi_rready  => rready
        );

    -- AXI4 slave BFM with staggered ready/valid delays
    axi_slave: process
        variable idx      : integer;
        variable got_aw   : boolean;
        variable got_w    : boolean;
        variable aw_a_lat : std_logic_vector(31 downto 0);
        variable w_d_lat  : std_logic_vector(31 downto 0);
        variable w_s_lat  : std_logic_vector(3 downto 0);
        variable tmp      : std_logic_vector(31 downto 0);
    begin
        wait until rst = '0';
        loop
            wait until rising_edge(clk);
            awready <= '0';
            wready  <= '0';
            bvalid  <= '0';
            arready <= '0';
            rvalid  <= '0';

            if arvalid = '1' then
                wait until rising_edge(clk);
                arready <= '1';
                axi_ar_count <= axi_ar_count + 1;
                idx := (to_integer(unsigned(araddr(14 downto 14))) * 16) + to_integer(unsigned(araddr(5 downto 2)));
                wait until rising_edge(clk);
                arready <= '0';
                for beat in 0 to to_integer(unsigned(arlen)) loop
                    wait until rising_edge(clk);
                    rdata  <= slave_mem(((idx / 16) * 16) + ((idx + beat) mod 16));
                    rvalid <= '1';
                    if beat = to_integer(unsigned(arlen)) then
                        rlast <= '1';
                    else
                        rlast <= '0';
                    end if;
                    loop
                        wait until rising_edge(clk);
                        exit when rready = '1';
                    end loop;
                    rvalid <= '0';
                end loop;
            elsif awvalid = '1' then
                -- Accept AW first, then receive (awlen + 1) W beats (supports both 1-beat uncached and 4-beat writeback)
                wait until rising_edge(clk);
                awready  <= '1';
                aw_a_lat := awaddr;
                idx      := (to_integer(unsigned(awaddr(14 downto 14))) * 16) + to_integer(unsigned(awaddr(5 downto 2)));
                axi_aw_count <= axi_aw_count + 1;
                wait until rising_edge(clk);
                awready  <= '0';

                for beat in 0 to to_integer(unsigned(awlen)) loop
                    loop
                        wait until rising_edge(clk);
                        exit when wvalid = '1';
                    end loop;
                    wready  <= '1';
                    w_d_lat := wdata;
                    w_s_lat := wstrb;
                    wait until rising_edge(clk);
                    wready  <= '0';

                    tmp := slave_mem(((idx / 16) * 16) + ((idx + beat) mod 16));
                    if w_s_lat(0) = '1' then tmp(7 downto 0)   := w_d_lat(7 downto 0);   end if;
                    if w_s_lat(1) = '1' then tmp(15 downto 8)  := w_d_lat(15 downto 8);  end if;
                    if w_s_lat(2) = '1' then tmp(23 downto 16) := w_d_lat(23 downto 16); end if;
                    if w_s_lat(3) = '1' then tmp(31 downto 24) := w_d_lat(31 downto 24); end if;
                    slave_mem(((idx / 16) * 16) + ((idx + beat) mod 16)) <= tmp;
                end loop;

                bvalid <= '1';
                loop
                    wait until rising_edge(clk);
                    exit when bready = '1';
                end loop;
                bvalid <= '0';
            end if;
        end loop;
    end process;

    stim: process
        variable ar_before  : integer;
        variable aw_before  : integer;
        variable stall_cnt  : integer;

        procedure do_dmem_write(
            addr   : std_logic_vector(31 downto 0);
            data   : std_logic_vector(31 downto 0);
            funct3 : std_logic_vector(2 downto 0)
        ) is
        begin
            dmem_req    <= '1';
            dmem_we     <= '1';
            dmem_funct3 <= funct3;
            dmem_addr   <= addr;
            dmem_wdata  <= data;
            wait for 1 ns;
            while stall = '1' loop
                wait until rising_edge(clk);
                wait for 1 ns;
            end loop;
            wait until rising_edge(clk);
            dmem_req <= '0';
            dmem_we  <= '0';
            wait until rising_edge(clk);
        end procedure;

        procedure do_dmem_read(
            addr       : std_logic_vector(31 downto 0);
            funct3     : std_logic_vector(2 downto 0);
            expected   : std_logic_vector(31 downto 0);
            stalls_out : out integer;
            msg        : string
        ) is
            variable cnt : integer := 0;
        begin
            dmem_req    <= '1';
            dmem_we     <= '0';
            dmem_funct3 <= funct3;
            dmem_addr   <= addr;
            wait for 1 ns;
            while stall = '1' loop
                cnt := cnt + 1;
                wait until rising_edge(clk);
                wait for 1 ns;
            end loop;
            assert dmem_rdata = expected report msg severity failure;
            stalls_out := cnt;
            wait until rising_edge(clk);
            dmem_req <= '0';
            wait until rising_edge(clk);
        end procedure;

        procedure do_ifetch(
            addr       : std_logic_vector(31 downto 0);
            expected   : std_logic_vector(31 downto 0);
            stalls_out : out integer;
            msg        : string
        ) is
            variable cnt : integer := 0;
        begin
            ifetch_req  <= '1';
            ifetch_addr <= addr;
            wait for 1 ns;
            while stall = '1' loop
                cnt := cnt + 1;
                wait until rising_edge(clk);
                wait for 1 ns;
            end loop;
            assert ifetch_data = expected report msg severity failure;
            stalls_out := cnt;
            wait until rising_edge(clk);
            ifetch_req <= '0';
            wait until rising_edge(clk);
        end procedure;
    begin
        rst <= '1';
        wait for CLK_PERIOD * 3;
        rst <= '0';
        wait until rising_edge(clk);

        -- 1. Write-Back, Write-Allocate stores (SW, SB, SH) into line 0, line 1, and conflicting tag 1
        aw_before := axi_aw_count;
        do_dmem_write(X"10000004", X"CAFEBABE", F3_WORD);
        do_dmem_write(X"10000006", X"00000080", F3_BYTE); -- -> 0xCA80BABE at 0x10000004 (0-cycle dbuf hit!)
        do_dmem_write(X"10000008", X"00008001", F3_HALF); -- -> 0x00008001 at 0x10000008 (0-cycle dbuf hit!)
        do_dmem_write(X"1000000C", X"DEADBEEF", F3_WORD); -- (0-cycle dbuf hit!)
        assert axi_aw_count = aw_before report "Write-back stores to line 0 must NOT issue AXI writes yet!" severity failure;

        do_dmem_write(X"10000010", X"11223344", F3_WORD); -- line 1 (clean allocate, 0 AXI writes)
        assert axi_aw_count = aw_before report "Clean miss to line 1 must NOT issue AXI writeback!" severity failure;

        -- Writing to conflicting tag 1 (0x10004004, same index 0) MUST evict dirty line 0 via 4-beat burst writeback!
        do_dmem_write(X"10004004", X"55667788", F3_WORD);
        assert axi_aw_count = aw_before + 1 report "Expected 1 dirty 4-beat writeback when tag 1 evicted dirty line 0!" severity failure;

        -- 2. Reload line 0 (evicts dirty tag 1 -> 1 more writeback, then 4-beat refill) and verify LB/LBU/LH/LHU/LW
        ar_before := axi_ar_count;
        aw_before := axi_aw_count;
        do_dmem_read(X"10000006", F3_BYTE, X"FFFFFF80", stall_cnt, "LB sign-extension after dirty writeback+reload failed");
        assert axi_aw_count = aw_before + 1 report "Expected dirty writeback of tag 1" severity failure;
        assert axi_ar_count = ar_before + 1 report "Expected 1 AXI burst refill on line 0 reload" severity failure;

        -- 3. D-Cache 0-cycle line-buffer (dbuf) hits across all words in line 0
        ar_before := axi_ar_count;
        do_dmem_read(X"10000006", F3_BYTE_U, X"00000080", stall_cnt, "LBU zero-extension failed");
        assert stall_cnt = 0 and axi_ar_count = ar_before report "Expected 0-cycle dbuf hit on LBU" severity failure;

        do_dmem_read(X"10000008", F3_HALF, X"FFFF8001", stall_cnt, "LH sign-extension failed");
        assert stall_cnt = 0 and axi_ar_count = ar_before report "Expected 0-cycle dbuf hit on LH" severity failure;

        do_dmem_read(X"10000008", F3_HALF_U, X"00008001", stall_cnt, "LHU zero-extension failed");
        assert stall_cnt = 0 and axi_ar_count = ar_before report "Expected 0-cycle dbuf hit on LHU" severity failure;

        do_dmem_read(X"1000000C", F3_WORD, X"DEADBEEF", stall_cnt, "LW word 3 failed");
        assert stall_cnt = 0 and axi_ar_count = ar_before report "Expected 0-cycle dbuf hit on LW word 3" severity failure;

        -- 4. D-Cache BRAM hit (line 1 is still in BRAM -> 0 AXI reads!)
        ar_before := axi_ar_count;
        do_dmem_read(X"10000010", F3_WORD, X"11223344", stall_cnt, "Line 1 BRAM hit failed");
        assert axi_ar_count = ar_before and stall_cnt = 2 report "Expected 2-cycle BRAM hit on line 1 with 0 AXI reads" severity failure;

        -- 5. Dirty store to line 0 (in BRAM, misses dbuf) -> 0 AXI writes, then read back 0-cycle dbuf hit!
        aw_before := axi_aw_count;
        ar_before := axi_ar_count;
        do_dmem_write(X"10000004", X"BEEFCAFE", F3_WORD);
        assert axi_aw_count = aw_before and axi_ar_count = ar_before report "BRAM-hit store must issue 0 AXI reads and 0 AXI writes!" severity failure;

        do_dmem_read(X"10000004", F3_WORD, X"BEEFCAFE", stall_cnt, "0-cycle dbuf read after write-back store failed");
        assert stall_cnt = 0 and axi_ar_count = ar_before report "Expected 0-cycle dbuf hit immediately after cached store" severity failure;

        -- Flush dirty line 0 to DDR3 via conflict with tag 1 so I-Cache sees updated DDR3 data
        do_dmem_read(X"10004004", F3_WORD, X"55667788", stall_cnt, "Tag 1 reload after dirty writeback failed");
        assert axi_aw_count = aw_before + 1 report "Expected dirty writeback of line 0 on conflict with tag 1" severity failure;

        -- 6. Uncached bypass test (0x10FF_0020 keyboard mailbox): every write & read hits AXI directly
        aw_before := axi_aw_count;
        ar_before := axi_ar_count;
        do_dmem_write(X"10FF0020", X"4B420005", F3_WORD);
        assert axi_aw_count = aw_before + 1 report "Uncached 0x10FF write must issue AXI write immediately!" severity failure;
        do_dmem_read(X"10FF0020", F3_WORD, X"4B420005", stall_cnt, "Uncached 0x10FF read mismatch");
        assert axi_ar_count = ar_before + 1 report "Uncached 0x10FF read must bypass D-Cache!" severity failure;
        do_dmem_read(X"10FF0020", F3_WORD, X"4B420005", stall_cnt, "Second uncached 0x10FF read mismatch");
        assert axi_ar_count = ar_before + 2 report "Second uncached 0x10FF read must ALSO bypass D-Cache!" severity failure;

        -- 7. I-Cache cold miss, 0-cycle ibuf sequential hits, BRAM hit, conflict miss
        ar_before := axi_ar_count;
        do_ifetch(X"10000004", X"BEEFCAFE", stall_cnt, "I-Cache cold miss failed");
        assert axi_ar_count = ar_before + 1 report "Expected AXI refill on I-Cache cold miss" severity failure;

        ar_before := axi_ar_count;
        do_ifetch(X"10000008", X"00008001", stall_cnt, "I-Cache ibuf hit word 2 failed");
        assert stall_cnt = 0 and axi_ar_count = ar_before report "Expected 0-cycle ibuf hit" severity failure;

        do_ifetch(X"1000000C", X"DEADBEEF", stall_cnt, "I-Cache ibuf hit word 3 failed");
        assert stall_cnt = 0 and axi_ar_count = ar_before report "Expected 0-cycle ibuf hit" severity failure;

        ar_before := axi_ar_count;
        do_ifetch(X"10004004", X"55667788", stall_cnt, "I-Cache conflict miss failed");
        assert axi_ar_count = ar_before + 1 report "Expected AXI refill on I-Cache conflict miss" severity failure;

        report "tb_AXI4_Master (Write-Back D-Cache + Uncached 0x10FF + I-Cache) passed successfully." severity note;
        std.env.stop;
        wait;
    end process;

end architecture sim;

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
            elsif awvalid = '1' or wvalid = '1' then
                got_aw := false;
                got_w  := false;
                -- Staggered: accept W first, then AW 1 cycle later
                while not (got_aw and got_w) loop
                    wait until rising_edge(clk);
                    if not got_w and wvalid = '1' then
                        wready  <= '1';
                        w_d_lat := wdata;
                        w_s_lat := wstrb;
                        got_w   := true;
                    else
                        wready <= '0';
                    end if;
                    if got_w and not got_aw and awvalid = '1' then
                        awready  <= '1';
                        aw_a_lat := awaddr;
                        got_aw   := true;
                    else
                        awready <= '0';
                    end if;
                end loop;
                wait until rising_edge(clk);
                awready <= '0';
                wready  <= '0';
                axi_aw_count <= axi_aw_count + 1;

                idx := (to_integer(unsigned(aw_a_lat(14 downto 14))) * 16) + to_integer(unsigned(aw_a_lat(5 downto 2)));
                tmp := slave_mem(idx);
                if w_s_lat(0) = '1' then tmp(7 downto 0)   := w_d_lat(7 downto 0);   end if;
                if w_s_lat(1) = '1' then tmp(15 downto 8)  := w_d_lat(15 downto 8);  end if;
                if w_s_lat(2) = '1' then tmp(23 downto 16) := w_d_lat(23 downto 16); end if;
                if w_s_lat(3) = '1' then tmp(31 downto 24) := w_d_lat(31 downto 24); end if;
                slave_mem(idx) <= tmp;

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

        -- 1. Populate DDR3 lines via SW, SB, SH
        do_dmem_write(X"10000004", X"CAFEBABE", F3_WORD);
        do_dmem_write(X"10000006", X"00000080", F3_BYTE); -- -> 0xCA80BABE at 0x10000004
        do_dmem_write(X"10000008", X"00008001", F3_HALF); -- -> 0x00008001 at 0x10000008
        do_dmem_write(X"1000000C", X"DEADBEEF", F3_WORD);
        do_dmem_write(X"10000010", X"11223344", F3_WORD); -- line 1
        do_dmem_write(X"10004004", X"55667788", F3_WORD); -- index 0, tag 1 (aliases line 0!)

        -- 2. D-Cache cold miss + 4-beat burst refill (LB sign-extension)
        ar_before := axi_ar_count;
        do_dmem_read(X"10000006", F3_BYTE, X"FFFFFF80", stall_cnt, "LB sign-extension failed");
        assert axi_ar_count = ar_before + 1 report "Expected 1 AXI burst refill on D-Cache cold miss" severity failure;
        assert stall_cnt > 2 report "Expected >2 stall cycles on cold miss" severity failure;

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

        -- 4. D-Cache BRAM hit (evict dbuf with line 1, then hit line 0 in BRAM with 0 AXI reads)
        ar_before := axi_ar_count;
        do_dmem_read(X"10000010", F3_WORD, X"11223344", stall_cnt, "Line 1 cold miss failed");
        assert axi_ar_count = ar_before + 1 report "Expected AXI refill for line 1" severity failure;

        ar_before := axi_ar_count;
        do_dmem_read(X"10000004", F3_WORD, X"CA80BABE", stall_cnt, "D-Cache BRAM hit data mismatch");
        assert axi_ar_count = ar_before report "D-Cache BRAM hit must NOT issue AXI read!" severity failure;
        assert stall_cnt = 2 report "Expected 2-cycle BRAM hit stall, got " & integer'image(stall_cnt) severity failure;

        -- 5. D-Cache conflict miss (same 10-bit index 0, different 14-bit tag 1)
        ar_before := axi_ar_count;
        do_dmem_read(X"10004004", F3_WORD, X"55667788", stall_cnt, "Conflict miss tag 1 failed");
        assert axi_ar_count = ar_before + 1 report "Expected AXI refill on tag conflict miss" severity failure;

        ar_before := axi_ar_count;
        do_dmem_read(X"10000004", F3_WORD, X"CA80BABE", stall_cnt, "Reload tag 0 after eviction failed");
        assert axi_ar_count = ar_before + 1 report "Expected AXI refill after tag 0 was evicted" severity failure;

        -- 6. Write-through coherency:
        --    6a. Write to line currently in dbuf -> must invalidate dbuf + BRAM
        do_dmem_write(X"10000004", X"A5A55A5A", F3_WORD);
        ar_before := axi_ar_count;
        do_dmem_read(X"10000004", F3_WORD, X"A5A55A5A", stall_cnt, "Coherency failed after dbuf write");
        assert axi_ar_count = ar_before + 1 report "Expected AXI refill after dbuf invalidation" severity failure;

        --    6b. Move line 1 into dbuf (line 0 is now BRAM-only), write to line 0
        ar_before := axi_ar_count;
        do_dmem_read(X"10000010", F3_WORD, X"11223344", stall_cnt, "Line 1 BRAM hit failed");
        assert axi_ar_count = ar_before report "Expected line 1 BRAM hit" severity failure;

        do_dmem_write(X"10000004", X"BEEFCAFE", F3_WORD);
        -- Line 1 must STILL be a 0-cycle dbuf hit!
        ar_before := axi_ar_count;
        do_dmem_read(X"10000010", F3_WORD, X"11223344", stall_cnt, "Line 1 should remain in dbuf");
        assert stall_cnt = 0 and axi_ar_count = ar_before report "Write to line 0 should not invalidate line 1 in dbuf" severity failure;
        -- Line 0 must miss BRAM and fetch updated data!
        ar_before := axi_ar_count;
        do_dmem_read(X"10000004", F3_WORD, X"BEEFCAFE", stall_cnt, "Coherency failed after BRAM-only write");
        assert axi_ar_count = ar_before + 1 report "Expected AXI refill after BRAM line invalidation" severity failure;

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
        do_ifetch(X"10000010", X"11223344", stall_cnt, "I-Cache line 1 cold miss failed");
        assert axi_ar_count = ar_before + 1 report "Expected AXI refill for I-Cache line 1" severity failure;

        ar_before := axi_ar_count;
        do_ifetch(X"10000004", X"BEEFCAFE", stall_cnt, "I-Cache BRAM hit failed");
        assert axi_ar_count = ar_before and stall_cnt = 2 report "Expected 2-cycle I-Cache BRAM hit with 0 AXI reads" severity failure;

        ar_before := axi_ar_count;
        do_ifetch(X"10004004", X"55667788", stall_cnt, "I-Cache conflict miss failed");
        assert axi_ar_count = ar_before + 1 report "Expected AXI refill on I-Cache conflict miss" severity failure;

        -- 8. Simultaneous ifetch miss + dmem write, while dmem_advance = '0' (div_stall active)
        aw_before := axi_aw_count;
        dmem_advance <= '0';
        ifetch_req   <= '1';
        ifetch_addr  <= X"10000010"; -- in I-Cache BRAM, misses ibuf (which holds 0x1000400x)
        dmem_req     <= '1';
        dmem_we      <= '1';
        dmem_funct3  <= F3_WORD;
        dmem_addr    <= X"1000000C";
        dmem_wdata   <= X"12345678";
        wait for 1 ns;
        while stall = '1' loop
            wait until rising_edge(clk);
            wait for 1 ns;
        end loop;
        assert ifetch_data = X"11223344" report "Simultaneous ifetch+write: ifetch mismatch" severity failure;
        -- Hold dmem_advance='0' for 3 cycles: write MUST NOT re-fire!
        for k in 1 to 3 loop
            wait until rising_edge(clk);
            wait for 1 ns;
            assert stall = '0' report "stall must stay 0 while dmem_advance=0 after completion" severity failure;
        end loop;
        assert axi_aw_count = aw_before + 1 report "Write must execute exactly once while dmem_advance=0" severity failure;
        dmem_advance <= '1';
        wait until rising_edge(clk);
        ifetch_req <= '0';
        dmem_req   <= '0';
        dmem_we    <= '0';
        wait until rising_edge(clk);

        -- Verify the simultaneous write landed in DDR3
        do_dmem_read(X"1000000C", F3_WORD, X"12345678", stall_cnt, "Simultaneous write data not committed");

        report "tb_AXI4_Master (all 8 cache/coherency/burst/hazard test groups) passed successfully." severity note;
        std.env.stop;
        wait;
    end process;

end architecture sim;

library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;
use work.Constants.ALL;

-- AXI4 Master with integrated 16 KB Direct-Mapped I-Cache + 16 KB Write-Back D-Cache
-- - Line size: 16 bytes (4 words), 1024 lines each (4-beat AXI4 INCR burst refill & writeback)
-- - 4-word line buffers (ibuf / dbuf) give 0-stall-cycle hits on sequential fetches, loads, AND stores
-- - D-Cache is write-back, write-allocate with per-line dirty bit (dc_dirty)
-- - 0x10FF_xxxx is uncached bypass for the ARM PS USB Keyboard Mailbox (0x10FF_0000..0x10FF_FFFF)
entity AXI4_Master is
    port(
        clk            : in  std_logic;
        rst            : in  std_logic;
        ifetch_advance : in  std_logic := '1';
        dmem_advance   : in  std_logic := '1';
        -- CPU Instruction Fetch interface (0x1xxxxxxx)
        ifetch_req     : in  std_logic;
        ifetch_addr    : in  std_logic_vector(WORD_WIDTH - 1 downto 0);
        ifetch_data    : out std_logic_vector(WORD_WIDTH - 1 downto 0);
        -- CPU Data Load/Store interface (0x1xxxxxxx)
        dmem_req       : in  std_logic;
        dmem_we        : in  std_logic;
        dmem_funct3    : in  std_logic_vector(2 downto 0);
        dmem_addr      : in  std_logic_vector(WORD_WIDTH - 1 downto 0);
        dmem_wdata     : in  std_logic_vector(WORD_WIDTH - 1 downto 0);
        dmem_rdata     : out std_logic_vector(WORD_WIDTH - 1 downto 0);
        -- Global CPU stall while cache lookup/refill/writeback or uncached transfer is in progress
        stall          : out std_logic;
        -- AXI4 Master Interface
        m_axi_awaddr   : out std_logic_vector(31 downto 0);
        m_axi_awlen    : out std_logic_vector(7 downto 0);
        m_axi_awsize   : out std_logic_vector(2 downto 0);
        m_axi_awburst  : out std_logic_vector(1 downto 0);
        m_axi_awvalid  : out std_logic;
        m_axi_awready  : in  std_logic;
        m_axi_wdata    : out std_logic_vector(31 downto 0);
        m_axi_wstrb    : out std_logic_vector(3 downto 0);
        m_axi_wlast    : out std_logic;
        m_axi_wvalid   : out std_logic;
        m_axi_wready   : in  std_logic;
        m_axi_bresp    : in  std_logic_vector(1 downto 0);
        m_axi_bvalid   : in  std_logic;
        m_axi_bready   : out std_logic;
        m_axi_araddr   : out std_logic_vector(31 downto 0);
        m_axi_arlen    : out std_logic_vector(7 downto 0);
        m_axi_arsize   : out std_logic_vector(2 downto 0);
        m_axi_arburst  : out std_logic_vector(1 downto 0);
        m_axi_arvalid  : out std_logic;
        m_axi_arready  : in  std_logic;
        m_axi_rdata    : in  std_logic_vector(31 downto 0);
        m_axi_rresp    : in  std_logic_vector(1 downto 0);
        m_axi_rlast    : in  std_logic;
        m_axi_rvalid   : in  std_logic;
        m_axi_rready   : out std_logic
    );
end entity AXI4_Master;

architecture Behavioral of AXI4_Master is
    -- 1024 lines x 16 bytes (4 words) = 16 KB each
    -- Address breakdown (28-bit DDR3 offset):
    --   [27:14] = 14-bit tag
    --   [13:4]  = 10-bit line index (0..1023)
    --   [3:2]   = 2-bit word offset (0..3)
    --   [1:0]   = byte offset
    type data_bank_t is array (0 to 1023) of std_logic_vector(31 downto 0);
    type tag_bank_t  is array (0 to 1023) of std_logic_vector(13 downto 0);
    type line_buf_t  is array (0 to 3)    of std_logic_vector(31 downto 0);

    -- I-Cache BRAM banks
    signal ic_w0, ic_w1, ic_w2, ic_w3 : data_bank_t := (others => (others => '0'));
    signal ic_tag                     : tag_bank_t  := (others => (others => '0'));
    signal ic_valid                   : std_logic_vector(1023 downto 0) := (others => '0');

    -- D-Cache BRAM banks (write-back)
    signal dc_w0, dc_w1, dc_w2, dc_w3 : data_bank_t := (others => (others => '0'));
    signal dc_tag                     : tag_bank_t  := (others => (others => '0'));
    signal dc_valid                   : std_logic_vector(1023 downto 0) := (others => '0');
    signal dc_dirty                   : std_logic_vector(1023 downto 0) := (others => '0');

    attribute ram_style : string;
    attribute ram_style of ic_w0, ic_w1, ic_w2, ic_w3, ic_tag : signal is "block";
    attribute ram_style of dc_w0, dc_w1, dc_w2, dc_w3, dc_tag : signal is "block";

    -- Synchronous BRAM read outputs
    signal ic_q0, ic_q1, ic_q2, ic_q3 : std_logic_vector(31 downto 0) := (others => '0');
    signal ic_tag_q                   : std_logic_vector(13 downto 0) := (others => '0');
    signal ic_valid_q                 : std_logic := '0';

    signal dc_q0, dc_q1, dc_q2, dc_q3 : std_logic_vector(31 downto 0) := (others => '0');
    signal dc_tag_q                   : std_logic_vector(13 downto 0) := (others => '0');
    signal dc_valid_q                 : std_logic := '0';
    signal dc_dirty_q                 : std_logic := '0';

    -- 4-word line buffers (0-stall-cycle hits for sequential fetches, loads, AND stores)
    signal ibuf_valid : std_logic := '0';
    signal ibuf_line  : std_logic_vector(27 downto 4) := (others => '0');
    signal ibuf_words : line_buf_t := (others => X"00000013");

    signal dbuf_valid : std_logic := '0';
    signal dbuf_line  : std_logic_vector(27 downto 4) := (others => '0');
    signal dbuf_words : line_buf_t := (others => (others => '0'));

    -- Dirty victim writeback buffer
    signal wb_words   : line_buf_t := (others => (others => '0'));
    signal wb_beat    : unsigned(1 downto 0) := (others => '0');

    -- Uncached bypass state (0x10FF_xxxx ARM PS Keyboard Mailbox)
    signal dmem_uncached : std_logic;
    signal dmem_uc_done  : std_logic := '0';
    signal uc_rdata_reg  : std_logic_vector(31 downto 0) := (others => '0');

    -- Hit & ready signals
    signal ibuf_hit     : std_logic;
    signal dbuf_hit     : std_logic;
    signal ifetch_ready : std_logic;
    signal dmem_ready   : std_logic;
    signal stall_s      : std_logic;

    signal dmem_word_raw  : std_logic_vector(31 downto 0);
    signal dmem_merged_w  : std_logic_vector(31 downto 0);

    -- FSM
    type state_t is (
        IDLE,
        IC_CHECK,
        DC_CHECK,
        WB_AW,
        WB_W,
        WB_B,
        REFILL_AR,
        REFILL_R,
        UC_AR,
        UC_R,
        UC_AW_W,
        UC_B
    );
    signal state        : state_t := IDLE;
    signal active_is_if : std_logic := '0';
    signal req_line     : std_logic_vector(27 downto 4) := (others => '0');
    signal refill_beat  : unsigned(1 downto 0) := (others => '0');

    -- BRAM access address
    signal ic_addr_idx  : integer range 0 to 1023;
    signal dc_addr_idx  : integer range 0 to 1023;

    -- AXI output registers
    signal awaddr_reg   : std_logic_vector(31 downto 0) := (others => '0');
    signal awlen_reg    : std_logic_vector(7 downto 0)  := (others => '0');
    signal awvalid_reg  : std_logic := '0';
    signal wdata_reg    : std_logic_vector(31 downto 0) := (others => '0');
    signal wstrb_reg    : std_logic_vector(3 downto 0)  := (others => '0');
    signal wlast_reg    : std_logic := '1';
    signal wvalid_reg   : std_logic := '0';
    signal bready_reg   : std_logic := '0';
    signal araddr_reg   : std_logic_vector(31 downto 0) := (others => '0');
    signal arlen_reg    : std_logic_vector(7 downto 0)  := (others => '0');
    signal arvalid_reg  : std_logic := '0';
    signal rready_reg   : std_logic := '0';
begin

    -- Uncached region: 0x10FF_0000..0x10FF_FFFF (shared ARM PS keyboard mailbox)
    dmem_uncached <= '1' when dmem_addr(31 downto 16) = X"10FF" else '0';

    -- 0-cycle line-buffer hit detection
    ibuf_hit <= '1' when (ibuf_valid = '1' and ifetch_addr(27 downto 4) = ibuf_line) else '0';
    dbuf_hit <= '1' when (dbuf_valid = '1' and dmem_addr(27 downto 4) = dbuf_line) else '0';

    ifetch_ready <= '1' when (ifetch_req = '0' or ibuf_hit = '1') else '0';
    dmem_ready   <= '1' when (dmem_req = '0' or
                              (dmem_uncached = '1' and dmem_uc_done = '1') or
                              (dmem_uncached = '0' and dbuf_hit = '1')) else '0';

    stall_s <= '1' when (state /= IDLE or ifetch_ready = '0' or dmem_ready = '0') else '0';
    stall   <= stall_s;

    -- Combinational data outputs from 4-word line buffers / uncached reg
    ifetch_data   <= ibuf_words(to_integer(unsigned(ifetch_addr(3 downto 2))));
    dmem_word_raw <= uc_rdata_reg when dmem_uncached = '1' else
                     dbuf_words(to_integer(unsigned(dmem_addr(3 downto 2))));

    -- Combinational byte/halfword merge for 0-cycle cached stores hitting dbuf
    process(dbuf_words, dmem_addr, dmem_funct3, dmem_wdata)
        variable cur : std_logic_vector(31 downto 0);
    begin
        cur := dbuf_words(to_integer(unsigned(dmem_addr(3 downto 2))));
        case dmem_funct3 is
            when F3_BYTE =>
                case dmem_addr(1 downto 0) is
                    when "00"   => cur(7 downto 0)   := dmem_wdata(7 downto 0);
                    when "01"   => cur(15 downto 8)  := dmem_wdata(7 downto 0);
                    when "10"   => cur(23 downto 16) := dmem_wdata(7 downto 0);
                    when others => cur(31 downto 24) := dmem_wdata(7 downto 0);
                end case;
            when F3_HALF =>
                if dmem_addr(1) = '0' then
                    cur(15 downto 0)  := dmem_wdata(15 downto 0);
                else
                    cur(31 downto 16) := dmem_wdata(15 downto 0);
                end if;
            when others =>
                cur := dmem_wdata;
        end case;
        dmem_merged_w <= cur;
    end process;

    -- AXI4 channel outputs
    m_axi_awaddr  <= awaddr_reg;
    m_axi_awlen   <= awlen_reg;
    m_axi_awsize  <= "010"; -- 4 bytes
    m_axi_awburst <= "01";  -- INCR
    m_axi_awvalid <= awvalid_reg;

    m_axi_wdata   <= wdata_reg;
    m_axi_wstrb   <= wstrb_reg;
    m_axi_wlast   <= wlast_reg;
    m_axi_wvalid  <= wvalid_reg;
    m_axi_bready  <= bready_reg;

    m_axi_araddr  <= araddr_reg;
    m_axi_arlen   <= arlen_reg;
    m_axi_arsize  <= "010"; -- 4 bytes
    m_axi_arburst <= "01";  -- INCR
    m_axi_arvalid <= arvalid_reg;
    m_axi_rready  <= rready_reg;

    -- Cache line index muxes (single-port BRAM address for both read and write)
    ic_addr_idx <= to_integer(unsigned(req_line(13 downto 4))) when state = REFILL_R else
                   to_integer(unsigned(ifetch_addr(13 downto 4)));
    dc_addr_idx <= to_integer(unsigned(req_line(13 downto 4))) when state = REFILL_R else
                   to_integer(unsigned(dmem_addr(13 downto 4)));

    -- Main FSM + BRAM read/write process
    process(clk)
        variable aw_done_next : std_logic;
        variable w_done_next  : std_logic;
        variable next_beat    : unsigned(1 downto 0);
    begin
        if rising_edge(clk) then
            -- Synchronous BRAM reads (inferred as RAMB36E1 / RAMB18E1)
            ic_q0      <= ic_w0(ic_addr_idx);
            ic_q1      <= ic_w1(ic_addr_idx);
            ic_q2      <= ic_w2(ic_addr_idx);
            ic_q3      <= ic_w3(ic_addr_idx);
            ic_tag_q   <= ic_tag(ic_addr_idx);
            ic_valid_q <= ic_valid(ic_addr_idx);

            dc_q0      <= dc_w0(dc_addr_idx);
            dc_q1      <= dc_w1(dc_addr_idx);
            dc_q2      <= dc_w2(dc_addr_idx);
            dc_q3      <= dc_w3(dc_addr_idx);
            dc_tag_q   <= dc_tag(dc_addr_idx);
            dc_valid_q <= dc_valid(dc_addr_idx);
            dc_dirty_q <= dc_dirty(dc_addr_idx);

            if rst = '1' then
                state        <= IDLE;
                active_is_if <= '0';
                ibuf_valid   <= '0';
                dbuf_valid   <= '0';
                ic_valid     <= (others => '0');
                dc_valid     <= (others => '0');
                dc_dirty     <= (others => '0');
                dmem_uc_done <= '0';
                uc_rdata_reg <= (others => '0');
                refill_beat  <= (others => '0');
                wb_beat      <= (others => '0');
                awaddr_reg   <= (others => '0');
                awlen_reg    <= (others => '0');
                awvalid_reg  <= '0';
                wdata_reg    <= (others => '0');
                wstrb_reg    <= (others => '0');
                wlast_reg    <= '1';
                wvalid_reg   <= '0';
                bready_reg   <= '0';
                araddr_reg   <= (others => '0');
                arlen_reg    <= (others => '0');
                arvalid_reg  <= '0';
                rready_reg   <= '0';
            else
                case state is
                    when IDLE =>
                        if stall_s = '0' then
                            -- Both stages retiring this edge
                            if dmem_advance = '1' then
                                dmem_uc_done <= '0';
                                -- 0-cycle cached store hitting dbuf: update dbuf + BRAM + dirty bit
                                if dmem_req = '1' and dmem_we = '1' and dmem_uncached = '0' then
                                    dbuf_words(to_integer(unsigned(dmem_addr(3 downto 2)))) <= dmem_merged_w;
                                    case dmem_addr(3 downto 2) is
                                        when "00"   => dc_w0(dc_addr_idx) <= dmem_merged_w;
                                        when "01"   => dc_w1(dc_addr_idx) <= dmem_merged_w;
                                        when "10"   => dc_w2(dc_addr_idx) <= dmem_merged_w;
                                        when others => dc_w3(dc_addr_idx) <= dmem_merged_w;
                                    end case;
                                    dc_dirty(dc_addr_idx) <= '1';
                                end if;
                            end if;

                        elsif dmem_req = '1' and dmem_uncached = '1' and dmem_uc_done = '0' then
                            -- Uncached bypass transfer (0x10FF_xxxx keyboard mailbox)
                            active_is_if <= '0';
                            if dmem_we = '1' then
                                awaddr_reg  <= dmem_addr(31 downto 2) & "00";
                                awlen_reg   <= "00000000"; -- 1 beat
                                awvalid_reg <= '1';
                                wlast_reg   <= '1';
                                wvalid_reg  <= '1';
                                case dmem_funct3 is
                                    when F3_BYTE =>
                                        wdata_reg <= dmem_wdata(7 downto 0) & dmem_wdata(7 downto 0) &
                                                     dmem_wdata(7 downto 0) & dmem_wdata(7 downto 0);
                                        case dmem_addr(1 downto 0) is
                                            when "00"   => wstrb_reg <= "0001";
                                            when "01"   => wstrb_reg <= "0010";
                                            when "10"   => wstrb_reg <= "0100";
                                            when others => wstrb_reg <= "1000";
                                        end case;
                                    when F3_HALF =>
                                        wdata_reg <= dmem_wdata(15 downto 0) & dmem_wdata(15 downto 0);
                                        if dmem_addr(1) = '0' then
                                            wstrb_reg <= "0011";
                                        else
                                            wstrb_reg <= "1100";
                                        end if;
                                    when others =>
                                        wdata_reg <= dmem_wdata;
                                        wstrb_reg <= "1111";
                                end case;
                                state <= UC_AW_W;
                            else
                                araddr_reg  <= dmem_addr(31 downto 2) & "00";
                                arlen_reg   <= "00000000"; -- 1 beat
                                arvalid_reg <= '1';
                                state       <= UC_AR;
                            end if;

                        elsif dmem_req = '1' and dmem_uncached = '0' and dbuf_hit = '0' then
                            -- Cached MEM load or store missed dbuf -> check BRAM next cycle
                            active_is_if <= '0';
                            req_line     <= dmem_addr(27 downto 4);
                            state        <= DC_CHECK;

                        elsif ifetch_req = '1' and ibuf_hit = '0' then
                            -- IF missed ibuf -> check BRAM next cycle
                            active_is_if <= '1';
                            req_line     <= ifetch_addr(27 downto 4);
                            state        <= IC_CHECK;
                        end if;

                    when DC_CHECK =>
                        if dc_valid_q = '1' and dc_tag_q = req_line(27 downto 14) then
                            -- D-Cache BRAM HIT! Load 4-word dbuf and return to IDLE
                            dbuf_words(0) <= dc_q0;
                            dbuf_words(1) <= dc_q1;
                            dbuf_words(2) <= dc_q2;
                            dbuf_words(3) <= dc_q3;
                            dbuf_line     <= req_line;
                            dbuf_valid    <= '1';
                            state         <= IDLE;
                        elsif dc_valid_q = '1' and dc_dirty_q = '1' then
                            -- Dirty victim eviction: 4-beat AXI4 burst writeback first
                            wb_words(0) <= dc_q0;
                            wb_words(1) <= dc_q1;
                            wb_words(2) <= dc_q2;
                            wb_words(3) <= dc_q3;
                            awaddr_reg  <= "0001" & dc_tag_q & req_line(13 downto 4) & "0000";
                            awlen_reg   <= "00000011"; -- 4-beat burst
                            awvalid_reg <= '1';
                            wb_beat     <= (others => '0');
                            state       <= WB_AW;
                        else
                            -- Clean miss: 4-beat AXI4 burst refill
                            araddr_reg  <= "0001" & req_line & "0000";
                            arlen_reg   <= "00000011"; -- 4-beat burst
                            arvalid_reg <= '1';
                            refill_beat <= (others => '0');
                            state       <= REFILL_AR;
                        end if;

                    when WB_AW =>
                        if m_axi_awready = '1' then
                            awvalid_reg <= '0';
                            wdata_reg   <= wb_words(0);
                            wstrb_reg   <= "1111";
                            wlast_reg   <= '0';
                            wvalid_reg  <= '1';
                            wb_beat     <= "00";
                            state       <= WB_W;
                        end if;

                    when WB_W =>
                        if m_axi_wready = '1' then
                            if wb_beat = "11" then
                                wvalid_reg <= '0';
                                bready_reg <= '1';
                                state      <= WB_B;
                            else
                                next_beat := wb_beat + 1;
                                wb_beat   <= next_beat;
                                wdata_reg <= wb_words(to_integer(next_beat));
                                if next_beat = "11" then
                                    wlast_reg <= '1';
                                else
                                    wlast_reg <= '0';
                                end if;
                            end if;
                        end if;

                    when WB_B =>
                        if m_axi_bvalid = '1' then
                            bready_reg  <= '0';
                            -- Victim flushed; now fetch the requested line
                            araddr_reg  <= "0001" & req_line & "0000";
                            arlen_reg   <= "00000011"; -- 4-beat burst
                            arvalid_reg <= '1';
                            refill_beat <= (others => '0');
                            state       <= REFILL_AR;
                        end if;

                    when IC_CHECK =>
                        if ic_valid_q = '1' and ic_tag_q = req_line(27 downto 14) then
                            -- I-Cache BRAM HIT! Load 4-word ibuf and return to IDLE
                            ibuf_words(0) <= ic_q0;
                            ibuf_words(1) <= ic_q1;
                            ibuf_words(2) <= ic_q2;
                            ibuf_words(3) <= ic_q3;
                            ibuf_line     <= req_line;
                            ibuf_valid    <= '1';
                            state         <= IDLE;
                        else
                            -- I-Cache MISS: 4-beat AXI4 burst refill
                            araddr_reg  <= "0001" & req_line & "0000";
                            arlen_reg   <= "00000011"; -- 4-beat burst
                            arvalid_reg <= '1';
                            refill_beat <= (others => '0');
                            state       <= REFILL_AR;
                        end if;

                    when REFILL_AR =>
                        if m_axi_arready = '1' then
                            arvalid_reg <= '0';
                            rready_reg  <= '1';
                            state       <= REFILL_R;
                        end if;

                    when REFILL_R =>
                        if m_axi_rvalid = '1' then
                            if active_is_if = '1' then
                                ibuf_words(to_integer(refill_beat)) <= m_axi_rdata;
                                case refill_beat is
                                    when "00"   => ic_w0(ic_addr_idx) <= m_axi_rdata;
                                    when "01"   => ic_w1(ic_addr_idx) <= m_axi_rdata;
                                    when "10"   => ic_w2(ic_addr_idx) <= m_axi_rdata;
                                    when others => ic_w3(ic_addr_idx) <= m_axi_rdata;
                                end case;
                                if refill_beat = "11" or m_axi_rlast = '1' then
                                    ic_tag(ic_addr_idx)   <= req_line(27 downto 14);
                                    ic_valid(ic_addr_idx) <= '1';
                                    ibuf_line             <= req_line;
                                    ibuf_valid            <= '1';
                                    rready_reg            <= '0';
                                    state                 <= IDLE;
                                else
                                    refill_beat <= refill_beat + 1;
                                end if;
                            else
                                dbuf_words(to_integer(refill_beat)) <= m_axi_rdata;
                                case refill_beat is
                                    when "00"   => dc_w0(dc_addr_idx) <= m_axi_rdata;
                                    when "01"   => dc_w1(dc_addr_idx) <= m_axi_rdata;
                                    when "10"   => dc_w2(dc_addr_idx) <= m_axi_rdata;
                                    when others => dc_w3(dc_addr_idx) <= m_axi_rdata;
                                end case;
                                if refill_beat = "11" or m_axi_rlast = '1' then
                                    dc_tag(dc_addr_idx)   <= req_line(27 downto 14);
                                    dc_valid(dc_addr_idx) <= '1';
                                    dc_dirty(dc_addr_idx) <= '0';
                                    dbuf_line             <= req_line;
                                    dbuf_valid            <= '1';
                                    rready_reg            <= '0';
                                    state                 <= IDLE;
                                else
                                    refill_beat <= refill_beat + 1;
                                end if;
                            end if;
                        end if;

                    when UC_AR =>
                        if m_axi_arready = '1' then
                            arvalid_reg <= '0';
                            rready_reg  <= '1';
                            state       <= UC_R;
                        end if;

                    when UC_R =>
                        if m_axi_rvalid = '1' then
                            uc_rdata_reg <= m_axi_rdata;
                            rready_reg   <= '0';
                            dmem_uc_done <= '1';
                            state        <= IDLE;
                        end if;

                    when UC_AW_W =>
                        aw_done_next := not awvalid_reg;
                        w_done_next  := not wvalid_reg;

                        if awvalid_reg = '1' and m_axi_awready = '1' then
                            awvalid_reg  <= '0';
                            aw_done_next := '1';
                        end if;

                        if wvalid_reg = '1' and m_axi_wready = '1' then
                            wvalid_reg  <= '0';
                            w_done_next := '1';
                        end if;

                        if aw_done_next = '1' and w_done_next = '1' then
                            bready_reg <= '1';
                            state      <= UC_B;
                        end if;

                    when UC_B =>
                        if m_axi_bvalid = '1' then
                            bready_reg   <= '0';
                            dmem_uc_done <= '1';
                            state        <= IDLE;
                        end if;
                end case;
            end if;
        end if;
    end process;

    -- Byte/halfword read alignment and sign/zero extension for DDR3 loads
    process(dmem_word_raw, dmem_funct3, dmem_addr)
        variable target_byte : std_logic_vector(7 downto 0);
        variable target_half : std_logic_vector(15 downto 0);
    begin
        case dmem_addr(1 downto 0) is
            when "00"   => target_byte := dmem_word_raw(7 downto 0);
            when "01"   => target_byte := dmem_word_raw(15 downto 8);
            when "10"   => target_byte := dmem_word_raw(23 downto 16);
            when others => target_byte := dmem_word_raw(31 downto 24);
        end case;

        if dmem_addr(1) = '0' then
            target_half := dmem_word_raw(15 downto 0);
        else
            target_half := dmem_word_raw(31 downto 16);
        end if;

        case dmem_funct3 is
            when F3_BYTE   => dmem_rdata <= std_logic_vector(resize(signed(target_byte), 32));
            when F3_BYTE_U => dmem_rdata <= std_logic_vector(resize(unsigned(target_byte), 32));
            when F3_HALF   => dmem_rdata <= std_logic_vector(resize(signed(target_half), 32));
            when F3_HALF_U => dmem_rdata <= std_logic_vector(resize(unsigned(target_half), 32));
            when others    => dmem_rdata <= dmem_word_raw;
        end case;
    end process;

end Behavioral;

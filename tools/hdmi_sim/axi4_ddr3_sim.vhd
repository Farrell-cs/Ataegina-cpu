library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

-- Behavioral AXI4 DDR3 Slave for GHDL simulation (64 MB backed by ddr3_sim.c via VHPIDIRECT).
-- Supports AXI4 single-beat and INCR burst reads (AR/R) and single/burst writes (AW/W/B).
entity axi4_ddr3_sim is
    port (
        clk           : in  std_logic;
        rst           : in  std_logic;
        s_axi_awaddr  : in  std_logic_vector(31 downto 0);
        s_axi_awlen   : in  std_logic_vector(7 downto 0);
        s_axi_awsize  : in  std_logic_vector(2 downto 0);
        s_axi_awburst : in  std_logic_vector(1 downto 0);
        s_axi_awvalid : in  std_logic;
        s_axi_awready : out std_logic;
        s_axi_wdata   : in  std_logic_vector(31 downto 0);
        s_axi_wstrb   : in  std_logic_vector(3 downto 0);
        s_axi_wlast   : in  std_logic;
        s_axi_wvalid  : in  std_logic;
        s_axi_wready  : out std_logic;
        s_axi_bresp   : out std_logic_vector(1 downto 0);
        s_axi_bvalid  : out std_logic;
        s_axi_bready  : in  std_logic;
        s_axi_araddr  : in  std_logic_vector(31 downto 0);
        s_axi_arlen   : in  std_logic_vector(7 downto 0);
        s_axi_arsize  : in  std_logic_vector(2 downto 0);
        s_axi_arburst : in  std_logic_vector(1 downto 0);
        s_axi_arvalid : in  std_logic;
        s_axi_arready : out std_logic;
        s_axi_rdata   : out std_logic_vector(31 downto 0);
        s_axi_rresp   : out std_logic_vector(1 downto 0);
        s_axi_rlast   : out std_logic;
        s_axi_rvalid  : out std_logic;
        s_axi_rready  : in  std_logic
    );
end entity axi4_ddr3_sim;

architecture sim of axi4_ddr3_sim is

    function c_ddr3_read32(addr_i : integer) return integer;
    attribute foreign of c_ddr3_read32 : function is "VHPIDIRECT c_ddr3_read32";

    procedure c_ddr3_write32(addr_i : integer; data_i : integer; wstrb_i : integer);
    attribute foreign of c_ddr3_write32 : procedure is "VHPIDIRECT c_ddr3_write32";

    function c_ddr3_read32(addr_i : integer) return integer is
    begin
        return 0;
    end function;

    procedure c_ddr3_write32(addr_i : integer; data_i : integer; wstrb_i : integer) is
    begin
        null;
    end procedure;

    -- Read channel FSM
    type rd_state_t is (RD_IDLE, RD_BURST);
    signal rd_state : rd_state_t := RD_IDLE;
    signal rd_addr  : unsigned(31 downto 0) := (others => '0');
    signal rd_left  : unsigned(7 downto 0) := (others => '0');
    signal rvalid_s : std_logic := '0';
    signal rlast_s  : std_logic := '0';
    signal rdata_s  : std_logic_vector(31 downto 0) := (others => '0');

    -- Write channel FSM
    type wr_state_t is (WR_IDLE, WR_DATA, WR_RESP);
    signal wr_state : wr_state_t := WR_IDLE;
    signal wr_addr  : unsigned(31 downto 0) := (others => '0');
    signal bvalid_s : std_logic := '0';

begin

    -- Read channel outputs
    s_axi_arready <= '1' when (rd_state = RD_IDLE and rst = '0') else '0';
    s_axi_rvalid  <= rvalid_s;
    s_axi_rlast   <= rlast_s;
    s_axi_rdata   <= rdata_s;
    s_axi_rresp   <= "00";

    -- Write channel outputs
    s_axi_awready <= '1' when (wr_state = WR_IDLE and rst = '0') else '0';
    s_axi_wready  <= '1' when ((wr_state = WR_IDLE or wr_state = WR_DATA) and rst = '0') else '0';
    s_axi_bvalid  <= bvalid_s;
    s_axi_bresp   <= "00";

    -- AXI4 Read Process
    rd_proc : process(clk)
        variable word_i    : integer;
        variable next_addr : unsigned(31 downto 0);
    begin
        if rising_edge(clk) then
            if rst = '1' then
                rd_state <= RD_IDLE;
                rvalid_s <= '0';
                rlast_s  <= '0';
                rdata_s  <= (others => '0');
            else
                case rd_state is
                    when RD_IDLE =>
                        rvalid_s <= '0';
                        rlast_s  <= '0';
                        if s_axi_arvalid = '1' then
                            rd_addr  <= unsigned(s_axi_araddr);
                            rd_left  <= unsigned(s_axi_arlen);
                            word_i   := c_ddr3_read32(to_integer(signed(s_axi_araddr)));
                            rdata_s  <= std_logic_vector(to_signed(word_i, 32));
                            rvalid_s <= '1';
                            if unsigned(s_axi_arlen) = 0 then
                                rlast_s <= '1';
                            else
                                rlast_s <= '0';
                            end if;
                            rd_state <= RD_BURST;
                        end if;

                    when RD_BURST =>
                        if rvalid_s = '1' and s_axi_rready = '1' then
                            if rd_left = 0 then
                                rvalid_s <= '0';
                                rlast_s  <= '0';
                                rd_state <= RD_IDLE;
                            else
                                next_addr := rd_addr + 4;
                                rd_addr   <= next_addr;
                                rd_left   <= rd_left - 1;
                                word_i    := c_ddr3_read32(to_integer(signed(std_logic_vector(next_addr))));
                                rdata_s   <= std_logic_vector(to_signed(word_i, 32));
                                rvalid_s  <= '1';
                                if rd_left = 1 then
                                    rlast_s <= '1';
                                else
                                    rlast_s <= '0';
                                end if;
                            end if;
                        end if;
                end case;
            end if;
        end if;
    end process;

    -- AXI4 Write Process
    wr_proc : process(clk)
        variable cur_addr : unsigned(31 downto 0);
    begin
        if rising_edge(clk) then
            if rst = '1' then
                wr_state <= WR_IDLE;
                bvalid_s <= '0';
            else
                case wr_state is
                    when WR_IDLE =>
                        bvalid_s <= '0';
                        if s_axi_awvalid = '1' and s_axi_wvalid = '1' then
                            cur_addr := unsigned(s_axi_awaddr);
                            c_ddr3_write32(
                                to_integer(signed(std_logic_vector(cur_addr))),
                                to_integer(signed(s_axi_wdata)),
                                to_integer(unsigned(s_axi_wstrb))
                            );
                            if s_axi_wlast = '1' then
                                bvalid_s <= '1';
                                wr_state <= WR_RESP;
                            else
                                wr_addr  <= cur_addr + 4;
                                wr_state <= WR_DATA;
                            end if;
                        elsif s_axi_awvalid = '1' then
                            wr_addr  <= unsigned(s_axi_awaddr);
                            wr_state <= WR_DATA;
                        end if;

                    when WR_DATA =>
                        if s_axi_wvalid = '1' then
                            c_ddr3_write32(
                                to_integer(signed(std_logic_vector(wr_addr))),
                                to_integer(signed(s_axi_wdata)),
                                to_integer(unsigned(s_axi_wstrb))
                            );
                            if s_axi_wlast = '1' then
                                bvalid_s <= '1';
                                wr_state <= WR_RESP;
                            else
                                wr_addr <= wr_addr + 4;
                            end if;
                        end if;

                    when WR_RESP =>
                        if bvalid_s = '1' and s_axi_bready = '1' then
                            bvalid_s <= '0';
                            wr_state <= WR_IDLE;
                        end if;
                end case;
            end if;
        end if;
    end process;

end architecture sim;

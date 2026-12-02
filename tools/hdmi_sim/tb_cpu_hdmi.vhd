library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity tb_cpu_hdmi is
    generic (
        FRAME_WIDTH  : integer := 1280;
        FRAME_HEIGHT : integer := 720
    );
end entity tb_cpu_hdmi;

architecture sim of tb_cpu_hdmi is
    constant CLK_PERIOD : time := 8 ns;

    signal clk         : std_logic := '0';
    signal rst         : std_logic := '1';
    signal btn         : std_logic_vector(2 downto 0) := "000";
    signal uart_rx     : std_logic := '1';
    signal led         : std_logic_vector(3 downto 0);
    signal hdmi_clk_p  : std_logic;
    signal hdmi_clk_n  : std_logic;
    signal hdmi_data_p : std_logic_vector(2 downto 0);
    signal hdmi_data_n : std_logic_vector(2 downto 0);
    signal rx_done     : std_logic;

    -- AXI4 DDR3 signals between CPU_Top and simulated DDR3
    signal cpu_clk_s     : std_logic;
    signal cpu_rst_s     : std_logic;
    signal m_axi_awaddr  : std_logic_vector(31 downto 0);
    signal m_axi_awlen   : std_logic_vector(7 downto 0);
    signal m_axi_awsize  : std_logic_vector(2 downto 0);
    signal m_axi_awburst : std_logic_vector(1 downto 0);
    signal m_axi_awvalid : std_logic;
    signal m_axi_awready : std_logic;
    signal m_axi_wdata   : std_logic_vector(31 downto 0);
    signal m_axi_wstrb   : std_logic_vector(3 downto 0);
    signal m_axi_wlast   : std_logic;
    signal m_axi_wvalid  : std_logic;
    signal m_axi_wready  : std_logic;
    signal m_axi_bresp   : std_logic_vector(1 downto 0);
    signal m_axi_bvalid  : std_logic;
    signal m_axi_bready  : std_logic;
    signal m_axi_araddr  : std_logic_vector(31 downto 0);
    signal m_axi_arlen   : std_logic_vector(7 downto 0);
    signal m_axi_arsize  : std_logic_vector(2 downto 0);
    signal m_axi_arburst : std_logic_vector(1 downto 0);
    signal m_axi_arvalid : std_logic;
    signal m_axi_arready : std_logic;
    signal m_axi_rdata   : std_logic_vector(31 downto 0);
    signal m_axi_rresp   : std_logic_vector(1 downto 0);
    signal m_axi_rlast   : std_logic;
    signal m_axi_rvalid  : std_logic;
    signal m_axi_rready  : std_logic;
begin

    clk <= not clk after CLK_PERIOD / 2;

    dut: entity work.CPU_Top
        generic map (
            IMEM_WORDS => 1024,
            DMEM_WORDS => 1024
        )
        port map (
            clk           => clk,
            rst           => rst,
            btn           => btn,
            uart_rx       => uart_rx,
            led           => led,
            hdmi_clk_p    => hdmi_clk_p,
            hdmi_clk_n    => hdmi_clk_n,
            hdmi_data_p   => hdmi_data_p,
            hdmi_data_n   => hdmi_data_n,
            cpu_clk_o     => cpu_clk_s,
            cpu_rst_o     => cpu_rst_s,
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

    ddr3: entity work.axi4_ddr3_sim
        port map (
            clk           => cpu_clk_s,
            rst           => cpu_rst_s,
            s_axi_awaddr  => m_axi_awaddr,
            s_axi_awlen   => m_axi_awlen,
            s_axi_awsize  => m_axi_awsize,
            s_axi_awburst => m_axi_awburst,
            s_axi_awvalid => m_axi_awvalid,
            s_axi_awready => m_axi_awready,
            s_axi_wdata   => m_axi_wdata,
            s_axi_wstrb   => m_axi_wstrb,
            s_axi_wlast   => m_axi_wlast,
            s_axi_wvalid  => m_axi_wvalid,
            s_axi_wready  => m_axi_wready,
            s_axi_bresp   => m_axi_bresp,
            s_axi_bvalid  => m_axi_bvalid,
            s_axi_bready  => m_axi_bready,
            s_axi_araddr  => m_axi_araddr,
            s_axi_arlen   => m_axi_arlen,
            s_axi_arsize  => m_axi_arsize,
            s_axi_arburst => m_axi_arburst,
            s_axi_arvalid => m_axi_arvalid,
            s_axi_arready => m_axi_arready,
            s_axi_rdata   => m_axi_rdata,
            s_axi_rresp   => m_axi_rresp,
            s_axi_rlast   => m_axi_rlast,
            s_axi_rvalid  => m_axi_rvalid,
            s_axi_rready  => m_axi_rready
        );

    rx: entity work.tmds_receiver
        generic map (
            FRAME_WIDTH  => FRAME_WIDTH,
            FRAME_HEIGHT => FRAME_HEIGHT
        )
        port map (
            tmds_clk_p  => hdmi_clk_p,
            tmds_clk_n  => hdmi_clk_n,
            tmds_data_p => hdmi_data_p,
            tmds_data_n => hdmi_data_n,
            btn_out     => btn,
            done        => rx_done
        );

    stim: process
    begin
        rst <= '1';
        wait for CLK_PERIOD * 20;
        rst <= '0';
        wait;
    end process;

end architecture sim;

library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;

-- Simulation-only zero-overhead Audio_Top stub for --fast-rgb / --fast video sims.
-- Removes I2C codec timer, chiptune synthesis, FIFO arrays, and I2S counters
-- from every 73.75 MHz CPU clock edge when verifying/running video & CPU logic.
entity Audio_Top is
    generic(
        I2C_CLK_DIV       : integer := 184;
        INIT_DELAY_CYCLES : integer := 737500;
        VMID_DELAY_CYCLES : integer := 5531250;
        STEP_SAMPLES      : integer := 7680
    );
    port(
        clk              : in    std_logic;
        rst              : in    std_logic;
        sw_mute          : in    std_logic;
        track_sel        : in    std_logic_vector(1 downto 0);
        mmio_mute        : in    std_logic := '0';
        pcm_mode_i       : in    std_logic := '0';
        pcm_mix_i        : in    std_logic := '0';
        pcm_wr_en_i      : in    std_logic := '0';
        pcm_wr_data_i    : in    std_logic_vector(31 downto 0) := (others => '0');
        pcm_flush_i      : in    std_logic := '0';
        pcm_full_o       : out   std_logic;
        pcm_empty_o      : out   std_logic;
        pcm_half_empty_o : out   std_logic;
        pcm_count_o      : out   unsigned(10 downto 0);
        init_done_o      : out   std_logic;
        ac_mclk          : out   std_logic;
        ac_bclk          : out   std_logic;
        ac_pblrc         : out   std_logic;
        ac_pbdat         : out   std_logic;
        ac_muten         : out   std_logic;
        ac_scl           : inout std_logic;
        ac_sda           : inout std_logic
    );
end entity Audio_Top;

architecture SimStub of Audio_Top is
begin
    pcm_full_o       <= '0';
    pcm_empty_o      <= '1';
    pcm_half_empty_o <= '1';
    pcm_count_o      <= (others => '0');
    init_done_o      <= '1';
    ac_mclk          <= '0';
    ac_bclk          <= '0';
    ac_pblrc         <= '0';
    ac_pbdat         <= '0';
    ac_muten         <= '1';
    ac_scl           <= 'Z';
    ac_sda           <= 'Z';
end architecture SimStub;

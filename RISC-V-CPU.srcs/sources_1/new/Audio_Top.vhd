library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;

-- Top-level audio subsystem integrating SSM2603 I2C initialization,
-- 2-voice chiptune synthesis, I2S transmission, and synchronized switch mute.
entity Audio_Top is
    generic(
        I2C_CLK_DIV       : integer := 184;
        INIT_DELAY_CYCLES : integer := 737500;
        VMID_DELAY_CYCLES : integer := 5531250;
        STEP_SAMPLES      : integer := 7680
    );
    port(
        clk         : in    std_logic;
        rst         : in    std_logic;
        sw_mute     : in    std_logic;
        track_sel   : in    std_logic_vector(1 downto 0);
        mmio_mute   : in    std_logic := '0';
        init_done_o : out   std_logic;
        ac_mclk     : out   std_logic;
        ac_bclk     : out   std_logic;
        ac_pblrc    : out   std_logic;
        ac_pbdat    : out   std_logic;
        ac_muten    : out   std_logic;
        ac_scl      : inout std_logic;
        ac_sda      : inout std_logic
    );
end entity Audio_Top;

architecture Structural of Audio_Top is

    signal sw_mute_meta : std_logic := '0';
    signal sw_mute_sync : std_logic := '0';
    signal eff_mute     : std_logic;
    signal init_done_s  : std_logic;
    signal sample_tick  : std_logic;
    signal left_sample  : signed(15 downto 0);
    signal right_sample : signed(15 downto 0);

begin

    -- 2-FF synchronizer for mechanical board slide switch
    process(clk)
    begin
        if rising_edge(clk) then
            if rst = '1' then
                sw_mute_meta <= '0';
                sw_mute_sync <= '0';
            else
                sw_mute_meta <= sw_mute;
                sw_mute_sync <= sw_mute_meta;
            end if;
        end if;
    end process;

    eff_mute    <= sw_mute_sync or mmio_mute;
    init_done_o <= init_done_s;
    ac_muten    <= init_done_s and (not eff_mute);

    u_i2c_init: entity work.SSM2603_I2C_Init
        generic map(
            I2C_CLK_DIV       => I2C_CLK_DIV,
            INIT_DELAY_CYCLES => INIT_DELAY_CYCLES,
            VMID_DELAY_CYCLES => VMID_DELAY_CYCLES
        )
        port map(
            clk       => clk,
            rst       => rst,
            i2c_scl   => ac_scl,
            i2c_sda   => ac_sda,
            init_done => init_done_s
        );

    u_synth: entity work.Chiptune_Synth
        generic map(
            STEP_SAMPLES => STEP_SAMPLES
        )
        port map(
            clk                => clk,
            rst                => rst,
            sample_tick        => sample_tick,
            track_sel          => track_sel,
            mute_i             => eff_mute,
            left_o             => left_sample,
            right_o            => right_sample,
            current_note_inc_o => open
        );

    u_i2s: entity work.I2S_Transmitter
        port map(
            clk           => clk,
            rst           => rst,
            mute_i        => eff_mute,
            left_sample   => left_sample,
            right_sample  => right_sample,
            sample_tick_o => sample_tick,
            ac_mclk       => ac_mclk,
            ac_bclk       => ac_bclk,
            ac_pblrc      => ac_pblrc,
            ac_pbdat      => ac_pbdat
        );

end architecture Structural;

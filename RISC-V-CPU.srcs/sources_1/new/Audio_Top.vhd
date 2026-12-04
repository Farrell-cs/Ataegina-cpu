library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;

-- Top-level audio subsystem integrating SSM2603 I2C initialization,
-- 2-voice chiptune synthesis, MMIO 1024-sample stereo PCM FIFO,
-- saturated audio routing/mixing, I2S transmission, and synchronized switch mute.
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

architecture Structural of Audio_Top is

    function sat16(val : signed(16 downto 0)) return signed is
    begin
        if val > to_signed(32767, 17) then
            return to_signed(32767, 16);
        elsif val < to_signed(-32768, 17) then
            return to_signed(-32768, 16);
        else
            return resize(val, 16);
        end if;
    end function sat16;

    signal sw_mute_meta : std_logic := '0';
    signal sw_mute_sync : std_logic := '0';
    signal eff_mute     : std_logic;
    signal init_done_s  : std_logic;
    signal sample_tick  : std_logic;

    signal synth_left   : signed(15 downto 0);
    signal synth_right  : signed(15 downto 0);
    signal pcm_dout     : std_logic_vector(31 downto 0);
    signal pcm_left     : signed(15 downto 0);
    signal pcm_right    : signed(15 downto 0);
    signal i2s_left     : signed(15 downto 0);
    signal i2s_right    : signed(15 downto 0);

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
            left_o             => synth_left,
            right_o            => synth_right,
            current_note_inc_o => open
        );

    u_pcm_fifo: entity work.PCM_FIFO
        port map(
            clk          => clk,
            rst          => rst,
            flush_i      => pcm_flush_i,
            wr_en        => pcm_wr_en_i,
            din          => pcm_wr_data_i,
            rd_en        => sample_tick,
            dout         => pcm_dout,
            full_o       => pcm_full_o,
            empty_o      => pcm_empty_o,
            half_empty_o => pcm_half_empty_o,
            count_o      => pcm_count_o
        );

    pcm_left  <= signed(pcm_dout(15 downto 0));
    pcm_right <= signed(pcm_dout(31 downto 16));

    i2s_left  <= sat16(resize(pcm_left, 17) + resize(synth_left, 17)) when (pcm_mode_i = '1' and pcm_mix_i = '1') else
                 pcm_left                                             when pcm_mode_i = '1' else
                 synth_left;

    i2s_right <= sat16(resize(pcm_right, 17) + resize(synth_right, 17)) when (pcm_mode_i = '1' and pcm_mix_i = '1') else
                 pcm_right                                              when pcm_mode_i = '1' else
                 synth_right;

    u_i2s: entity work.I2S_Transmitter
        port map(
            clk           => clk,
            rst           => rst,
            mute_i        => eff_mute,
            left_sample   => i2s_left,
            right_sample  => i2s_right,
            sample_tick_o => sample_tick,
            ac_mclk       => ac_mclk,
            ac_bclk       => ac_bclk,
            ac_pblrc      => ac_pblrc,
            ac_pbdat      => ac_pbdat
        );

end architecture Structural;

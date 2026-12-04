library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;

-- 2-voice polyphonic chiptune synthesizer (25% pulse lead + triangle bass)
-- playing 4 selectable 16-step melody loops using 24-bit phase accumulators
-- at fs = 73.75 MHz / 1536 = 48,014.32 Hz.
entity Chiptune_Synth is
    generic(
        STEP_SAMPLES : integer := 7680 -- ~160 ms per step @ 48.014 kHz
    );
    port(
        clk                : in  std_logic;
        rst                : in  std_logic;
        sample_tick        : in  std_logic;
        track_sel          : in  std_logic_vector(1 downto 0);
        mute_i             : in  std_logic;
        left_o             : out signed(15 downto 0);
        right_o            : out signed(15 downto 0);
        current_note_inc_o : out unsigned(23 downto 0)
    );
end entity Chiptune_Synth;

architecture Behavioral of Chiptune_Synth is

    -- 24-bit phase increments: round(freq_hz * 2^24 / 48014.3229)
    constant INC_REST : unsigned(23 downto 0) := to_unsigned(0, 24);
    constant INC_C3   : unsigned(23 downto 0) := to_unsigned(45708, 24);
    constant INC_D3   : unsigned(23 downto 0) := to_unsigned(51305, 24);
    constant INC_E3   : unsigned(23 downto 0) := to_unsigned(57588, 24);
    constant INC_F3   : unsigned(23 downto 0) := to_unsigned(61012, 24);
    constant INC_G3   : unsigned(23 downto 0) := to_unsigned(68486, 24);
    constant INC_A3   : unsigned(23 downto 0) := to_unsigned(76873, 24);
    constant INC_BB3  : unsigned(23 downto 0) := to_unsigned(81443, 24);
    constant INC_B3   : unsigned(23 downto 0) := to_unsigned(86286, 24);

    constant INC_F4   : unsigned(23 downto 0) := to_unsigned(122028, 24);
    constant INC_G4   : unsigned(23 downto 0) := to_unsigned(136973, 24);
    constant INC_A4   : unsigned(23 downto 0) := to_unsigned(153745, 24);
    constant INC_BB4  : unsigned(23 downto 0) := to_unsigned(162886, 24);
    constant INC_B4   : unsigned(23 downto 0) := to_unsigned(172572, 24);
    constant INC_C5   : unsigned(23 downto 0) := to_unsigned(182834, 24);
    constant INC_D5   : unsigned(23 downto 0) := to_unsigned(205225, 24);
    constant INC_E5   : unsigned(23 downto 0) := to_unsigned(230355, 24);
    constant INC_F5   : unsigned(23 downto 0) := to_unsigned(244056, 24);
    constant INC_FS5  : unsigned(23 downto 0) := to_unsigned(258568, 24);
    constant INC_G5   : unsigned(23 downto 0) := to_unsigned(273942, 24);
    constant INC_A5   : unsigned(23 downto 0) := to_unsigned(307490, 24);

    constant INC_E4   : unsigned(23 downto 0) := to_unsigned(115179, 24);

    type track_notes_t is array (0 to 15) of unsigned(23 downto 0);
    type all_tracks_t  is array (0 to 3) of track_notes_t;

    -- Track 0: Ataegina OS Menu (calm C major / A minor arpeggio)
    -- Track 1: DOOM / Raycaster (driving E-minor metal riff)
    -- Track 2: Game Boy / GBC (upbeat F-major chiptune)
    -- Track 3: Pong / Mandelbrot / Bad Apple (arcade synth loop)
    constant LEAD_ROM : all_tracks_t := (
        0 => (INC_C5, INC_E5, INC_G5, INC_B4, INC_A4, INC_E5, INC_G5, INC_E5,
              INC_F5, INC_C5, INC_A4, INC_F4, INC_G4, INC_D5, INC_B4, INC_G4),
        1 => (INC_E4, INC_E4, INC_E5, INC_E4, INC_E4, INC_D5, INC_E4, INC_E4,
              INC_C5, INC_E4, INC_E4, INC_BB4, INC_E4, INC_E4, INC_B4, INC_C5),
        2 => (INC_C5, INC_F5, INC_A5, INC_G5, INC_F5, INC_D5, INC_C5, INC_REST,
              INC_BB4, INC_D5, INC_F5, INC_E5, INC_D5, INC_C5, INC_A4, INC_G4),
        3 => (INC_A4, INC_C5, INC_E5, INC_A5, INC_G5, INC_E5, INC_C5, INC_D5,
              INC_E5, INC_G5, INC_FS5, INC_D5, INC_E5, INC_C5, INC_B4, INC_G4)
    );

    constant BASS_ROM : all_tracks_t := (
        0 => (INC_C3, INC_C3, INC_G3, INC_G3, INC_A3, INC_A3, INC_E3, INC_E3,
              INC_F3, INC_F3, INC_C3, INC_C3, INC_G3, INC_G3, INC_G3, INC_D3),
        1 => (INC_E3, INC_E3, INC_E3, INC_E3, INC_E3, INC_E3, INC_E3, INC_E3,
              INC_C3, INC_C3, INC_C3, INC_C3, INC_BB3, INC_BB3, INC_B3, INC_C3),
        2 => (INC_F3, INC_C3, INC_F3, INC_C3, INC_D3, INC_A3, INC_F3, INC_C3,
              INC_BB3, INC_F3, INC_G3, INC_C3, INC_F3, INC_C3, INC_F3, INC_E3),
        3 => (INC_A3, INC_A3, INC_E3, INC_A3, INC_G3, INC_G3, INC_D3, INC_G3,
              INC_C3, INC_C3, INC_D3, INC_D3, INC_E3, INC_E3, INC_E3, INC_G3)
    );

    signal prev_track_sel : std_logic_vector(1 downto 0) := "00";
    signal step_idx       : integer range 0 to 15 := 0;
    signal step_cnt       : integer range 0 to STEP_SAMPLES - 1 := 0;
    signal phase1         : unsigned(23 downto 0) := (others => '0');
    signal phase2         : unsigned(23 downto 0) := (others => '0');
    signal left_r         : signed(15 downto 0) := (others => '0');
    signal right_r        : signed(15 downto 0) := (others => '0');

begin

    left_o             <= (others => '0') when mute_i = '1' else left_r;
    right_o            <= (others => '0') when mute_i = '1' else right_r;
    current_note_inc_o <= LEAD_ROM(to_integer(unsigned(track_sel)))(step_idx);

    process(clk)
        variable t_idx       : integer range 0 to 3;
        variable inc1        : unsigned(23 downto 0);
        variable inc2        : unsigned(23 downto 0);
        variable next_phase1 : unsigned(23 downto 0);
        variable next_phase2 : unsigned(23 downto 0);
        variable amp1        : integer;
        variable v1          : signed(15 downto 0);
        variable tri_raw     : integer;
        variable v2          : signed(15 downto 0);
    begin
        if rising_edge(clk) then
            if rst = '1' then
                prev_track_sel <= track_sel;
                step_idx       <= 0;
                step_cnt       <= 0;
                phase1         <= (others => '0');
                phase2         <= (others => '0');
                left_r         <= (others => '0');
                right_r        <= (others => '0');
            else
                if track_sel /= prev_track_sel then
                    prev_track_sel <= track_sel;
                    step_idx       <= 0;
                    step_cnt       <= 0;
                    phase1         <= (others => '0');
                    phase2         <= (others => '0');
                elsif sample_tick = '1' then
                    t_idx := to_integer(unsigned(track_sel));
                    inc1  := LEAD_ROM(t_idx)(step_idx);
                    inc2  := BASS_ROM(t_idx)(step_idx);

                    if inc1 = 0 then
                        next_phase1 := (others => '0');
                    else
                        next_phase1 := phase1 + inc1;
                    end if;

                    if inc2 = 0 then
                        next_phase2 := (others => '0');
                    else
                        next_phase2 := phase2 + inc2;
                    end if;

                    phase1 <= next_phase1;
                    phase2 <= next_phase2;

                    -- Voice 1: 25% pulse wave with 2-level decay envelope
                    if inc1 = 0 then
                        v1 := (others => '0');
                    else
                        if step_cnt < (STEP_SAMPLES / 2) then
                            amp1 := 4096;
                        else
                            amp1 := 2048;
                        end if;
                        if next_phase1(23 downto 22) = "00" then
                            v1 := to_signed(amp1, 16);
                        else
                            v1 := to_signed(-amp1, 16);
                        end if;
                    end if;

                    -- Voice 2: 7-bit triangle wave bass
                    if inc2 = 0 then
                        v2 := (others => '0');
                    else
                        if next_phase2(23) = '0' then
                            tri_raw := to_integer(next_phase2(22 downto 16)) - 64;
                        else
                            tri_raw := 63 - to_integer(next_phase2(22 downto 16));
                        end if;
                        v2 := shift_left(to_signed(tri_raw, 16), 5); -- -2048 .. +2016
                    end if;

                    -- Slight stereo pan while keeping full headroom (max +/- 6144)
                    left_r  <= v1 + (v2 - shift_right(v2, 2));
                    right_r <= (v1 - shift_right(v1, 2)) + v2;

                    if step_cnt = STEP_SAMPLES - 1 then
                        step_cnt <= 0;
                        if step_idx = 15 then
                            step_idx <= 0;
                        else
                            step_idx <= step_idx + 1;
                        end if;
                    else
                        step_cnt <= step_cnt + 1;
                    end if;
                end if;
            end if;
        end if;
    end process;

end architecture Behavioral;

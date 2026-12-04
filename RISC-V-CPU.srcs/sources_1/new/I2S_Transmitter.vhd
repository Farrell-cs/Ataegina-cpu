library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;

-- Standard 16-bit stereo I2S transmitter clocked wholly on cpu_clk (73.75 MHz)
-- without gated clocks:
--   MCLK  = clk / 6    = 12.2917 MHz (256 * fs)
--   BCLK  = clk / 24   =  3.0729 MHz (64 * fs)
--   PBLRC = clk / 1536 = 48.0143 kHz (fs, Left low / Right high)
entity I2S_Transmitter is
    port(
        clk           : in  std_logic;
        rst           : in  std_logic;
        mute_i        : in  std_logic;
        left_sample   : in  signed(15 downto 0);
        right_sample  : in  signed(15 downto 0);
        sample_tick_o : out std_logic;
        ac_mclk       : out std_logic;
        ac_bclk       : out std_logic;
        ac_pblrc      : out std_logic;
        ac_pbdat      : out std_logic
    );
end entity I2S_Transmitter;

architecture Behavioral of I2S_Transmitter is

    signal mclk_cnt      : integer range 0 to 5 := 0;
    signal bclk_cnt      : integer range 0 to 23 := 0;
    signal slot_cnt      : integer range 0 to 63 := 0;

    signal left_reg      : signed(15 downto 0) := (others => '0');
    signal right_reg     : signed(15 downto 0) := (others => '0');

    signal mclk_r        : std_logic := '0';
    signal bclk_r        : std_logic := '0';
    signal pblrc_r       : std_logic := '0';
    signal pbdat_r       : std_logic := '0';
    signal sample_tick_r : std_logic := '0';

begin

    ac_mclk       <= mclk_r;
    ac_bclk       <= bclk_r;
    ac_pblrc      <= pblrc_r;
    ac_pbdat      <= pbdat_r;
    sample_tick_o <= sample_tick_r;

    process(clk)
        variable next_mclk : integer range 0 to 5;
        variable next_bclk : integer range 0 to 23;
        variable next_slot : integer range 0 to 63;
        variable ch_slot   : integer range 0 to 31;
    begin
        if rising_edge(clk) then
            if rst = '1' then
                mclk_cnt      <= 0;
                bclk_cnt      <= 0;
                slot_cnt      <= 0;
                left_reg      <= (others => '0');
                right_reg     <= (others => '0');
                mclk_r        <= '0';
                bclk_r        <= '0';
                pblrc_r       <= '0';
                pbdat_r       <= '0';
                sample_tick_r <= '0';
            else
                -- Advance sub-counters modulo 6, 24, and 64 (total 1536 clk cycles/frame)
                if mclk_cnt = 5 then
                    next_mclk := 0;
                else
                    next_mclk := mclk_cnt + 1;
                end if;

                if bclk_cnt = 23 then
                    next_bclk := 0;
                    if slot_cnt = 63 then
                        next_slot := 0;
                    else
                        next_slot := slot_cnt + 1;
                    end if;
                else
                    next_bclk := bclk_cnt + 1;
                    next_slot := slot_cnt;
                end if;

                mclk_cnt <= next_mclk;
                bclk_cnt <= next_bclk;
                slot_cnt <= next_slot;

                if next_mclk < 3 then
                    mclk_r <= '0';
                else
                    mclk_r <= '1';
                end if;

                if next_bclk < 12 then
                    bclk_r <= '0';
                else
                    bclk_r <= '1';
                end if;

                if next_slot < 32 then
                    pblrc_r <= '0';
                else
                    pblrc_r <= '1';
                end if;

                if next_slot = 0 and next_bclk = 0 then
                    sample_tick_r <= '1';
                    if mute_i = '1' then
                        left_reg  <= (others => '0');
                        right_reg <= (others => '0');
                    else
                        left_reg  <= left_sample;
                        right_reg <= right_sample;
                    end if;
                else
                    sample_tick_r <= '0';
                end if;

                -- Shift out I2S data on falling BCLK edge (1-BCLK delay after PBLRC edge)
                if next_bclk = 0 then
                    if next_slot < 32 then
                        ch_slot := next_slot;
                    else
                        ch_slot := next_slot - 32;
                    end if;

                    if ch_slot = 0 or ch_slot > 16 then
                        pbdat_r <= '0';
                    elsif next_slot < 32 then
                        pbdat_r <= left_reg(16 - ch_slot);
                    else
                        pbdat_r <= right_reg(16 - ch_slot);
                    end if;
                end if;
            end if;
        end if;
    end process;

end architecture Behavioral;

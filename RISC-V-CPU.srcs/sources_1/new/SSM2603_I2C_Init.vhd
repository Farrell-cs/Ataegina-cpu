library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;

-- Initializes the Digilent Zybo Z7-10 onboard SSM2603 audio codec over I2C
-- (7-bit address 0x1A, write byte 0x34) using open-drain outputs on cpu_clk.
entity SSM2603_I2C_Init is
    generic(
        I2C_CLK_DIV       : integer := 184;      -- ~100.2 kHz SCL @ 73.75 MHz (4 * 184)
        INIT_DELAY_CYCLES : integer := 737500;   -- ~10 ms reset settle @ 73.75 MHz
        VMID_DELAY_CYCLES : integer := 5531250   -- ~75 ms VMID capacitor charge @ 73.75 MHz
    );
    port(
        clk       : in    std_logic;
        rst       : in    std_logic;
        i2c_scl   : inout std_logic;
        i2c_sda   : inout std_logic;
        init_done : out   std_logic
    );
end entity SSM2603_I2C_Init;

architecture Behavioral of SSM2603_I2C_Init is

    constant I2C_ADDR_W : std_logic_vector(7 downto 0) := X"34"; -- 0x1A << 1 | W(0)
    constant NUM_CMDS   : integer := 12;

    type cmd_rom_t is array (0 to NUM_CMDS - 1) of std_logic_vector(15 downto 0);

    -- Pack 7-bit register address [15:9] and 9-bit register data [8:0].
    -- SSM2603 R6 power bits are active-high power-down (1 = off, 0 = on).
    constant CMD_ROM : cmd_rom_t := (
        0  => "0001111" & "000000000", -- R15 (0x0F) = 0x000: Software Reset
        1  => "0000110" & "000110111", -- R6  (0x06) = 0x037: Power on DAC/CLK; hold OUTPD/OSC/ADC/MIC/LINEIN off
        2  => "0000000" & "010010111", -- R0  (0x00) = 0x097: Left ADC input muted
        3  => "0000001" & "010010111", -- R1  (0x01) = 0x097: Right ADC input muted
        4  => "0000010" & "101111001", -- R2  (0x02) = 0x179: Left HP/DAC 0 dB, both channels, zero-cross
        5  => "0000011" & "101111001", -- R3  (0x03) = 0x179: Right HP/DAC 0 dB, zero-cross
        6  => "0000100" & "000010000", -- R4  (0x04) = 0x010: Analog path DACSEL=1, bypass off
        7  => "0000101" & "000000000", -- R5  (0x05) = 0x000: Digital path DACMU=0 (unmuted)
        8  => "0000111" & "000000010", -- R7  (0x07) = 0x002: Digital I/F I2S 16-bit Slave
        9  => "0001000" & "000000000", -- R8  (0x08) = 0x000: Sampling normal 48 kHz @ 256fs
        10 => "0001001" & "000000001", -- R9  (0x09) = 0x001: Active = 1
        11 => "0000110" & "000100111"  -- R6  (0x06) = 0x027: Clear OUTPD=0 after VMID charge
    );

    type state_t is (
        ST_START_0, ST_START_1, ST_START_2,
        ST_BIT_0,   ST_BIT_1,   ST_BIT_2,   ST_BIT_3,
        ST_ACK_0,   ST_ACK_1,   ST_ACK_2,   ST_ACK_3,
        ST_STOP_0,  ST_STOP_1,  ST_STOP_2,  ST_STOP_3,
        ST_DELAY,
        ST_DONE
    );

    signal state       : state_t := ST_START_0;
    signal div_cnt     : integer range 0 to I2C_CLK_DIV - 1 := 0;
    signal delay_cnt   : integer range 0 to VMID_DELAY_CYCLES := 0;
    signal cmd_idx     : integer range 0 to NUM_CMDS - 1 := 0;
    signal byte_idx    : integer range 0 to 2 := 0;
    signal bit_idx     : integer range 0 to 7 := 7;
    signal tx_byte     : std_logic_vector(7 downto 0) := I2C_ADDR_W;
    signal scl_out     : std_logic := '1';
    signal sda_out     : std_logic := '1';
    signal init_done_r : std_logic := '0';

begin

    -- Open-drain I2C drivers: pull low actively, release to 'Z' for external pull-up
    i2c_scl   <= '0' when scl_out = '0' else 'Z';
    i2c_sda   <= '0' when sda_out = '0' else 'Z';
    init_done <= init_done_r;

    process(clk)
        variable cur_cmd : std_logic_vector(15 downto 0);
    begin
        if rising_edge(clk) then
            if rst = '1' then
                state       <= ST_START_0;
                div_cnt     <= 0;
                delay_cnt   <= 0;
                cmd_idx     <= 0;
                byte_idx    <= 0;
                bit_idx     <= 7;
                tx_byte     <= I2C_ADDR_W;
                scl_out     <= '1';
                sda_out     <= '1';
                init_done_r <= '0';
            elsif state = ST_DELAY then
                scl_out <= '1';
                sda_out <= '1';
                if delay_cnt = 0 then
                    cmd_idx <= cmd_idx + 1;
                    div_cnt <= 0;
                    state   <= ST_START_0;
                else
                    delay_cnt <= delay_cnt - 1;
                end if;
            elsif state = ST_DONE then
                scl_out     <= '1';
                sda_out     <= '1';
                init_done_r <= '1';
            else
                if div_cnt < I2C_CLK_DIV - 1 then
                    div_cnt <= div_cnt + 1;
                else
                    div_cnt <= 0;
                    cur_cmd := CMD_ROM(cmd_idx);

                    case state is
                        when ST_START_0 =>
                            scl_out <= '1';
                            sda_out <= '1';
                            state   <= ST_START_1;

                        when ST_START_1 =>
                            scl_out <= '1';
                            sda_out <= '0'; -- START: SDA falls while SCL high
                            state   <= ST_START_2;

                        when ST_START_2 =>
                            scl_out  <= '0';
                            sda_out  <= '0';
                            byte_idx <= 0;
                            bit_idx  <= 7;
                            tx_byte  <= I2C_ADDR_W;
                            state    <= ST_BIT_0;

                        when ST_BIT_0 =>
                            scl_out <= '0';
                            sda_out <= tx_byte(bit_idx);
                            state   <= ST_BIT_1;

                        when ST_BIT_1 =>
                            scl_out <= '1';
                            state   <= ST_BIT_2;

                        when ST_BIT_2 =>
                            scl_out <= '1';
                            state   <= ST_BIT_3;

                        when ST_BIT_3 =>
                            scl_out <= '0';
                            if bit_idx = 0 then
                                state <= ST_ACK_0;
                            else
                                bit_idx <= bit_idx - 1;
                                state   <= ST_BIT_0;
                            end if;

                        when ST_ACK_0 =>
                            scl_out <= '0';
                            sda_out <= '1'; -- Release SDA for slave ACK
                            state   <= ST_ACK_1;

                        when ST_ACK_1 =>
                            scl_out <= '1';
                            state   <= ST_ACK_2;

                        when ST_ACK_2 =>
                            scl_out <= '1';
                            state   <= ST_ACK_3;

                        when ST_ACK_3 =>
                            scl_out <= '0';
                            if byte_idx = 0 then
                                byte_idx <= 1;
                                tx_byte  <= cur_cmd(15 downto 8);
                                bit_idx  <= 7;
                                state    <= ST_BIT_0;
                            elsif byte_idx = 1 then
                                byte_idx <= 2;
                                tx_byte  <= cur_cmd(7 downto 0);
                                bit_idx  <= 7;
                                state    <= ST_BIT_0;
                            else
                                sda_out <= '0';
                                state   <= ST_STOP_0;
                            end if;

                        when ST_STOP_0 =>
                            scl_out <= '0';
                            sda_out <= '0';
                            state   <= ST_STOP_1;

                        when ST_STOP_1 =>
                            scl_out <= '1';
                            sda_out <= '0';
                            state   <= ST_STOP_2;

                        when ST_STOP_2 =>
                            scl_out <= '1';
                            sda_out <= '1'; -- STOP: SDA rises while SCL high
                            state   <= ST_STOP_3;

                        when ST_STOP_3 =>
                            scl_out <= '1';
                            sda_out <= '1';
                            if cmd_idx = 0 then
                                if INIT_DELAY_CYCLES > 0 then
                                    delay_cnt <= INIT_DELAY_CYCLES - 1;
                                    state     <= ST_DELAY;
                                else
                                    cmd_idx <= cmd_idx + 1;
                                    state   <= ST_START_0;
                                end if;
                            elsif cmd_idx = 9 then
                                if VMID_DELAY_CYCLES > 0 then
                                    delay_cnt <= VMID_DELAY_CYCLES - 1;
                                    state     <= ST_DELAY;
                                else
                                    cmd_idx <= cmd_idx + 1;
                                    state   <= ST_START_0;
                                end if;
                            elsif cmd_idx = NUM_CMDS - 1 then
                                state <= ST_DONE;
                            else
                                cmd_idx <= cmd_idx + 1;
                                state   <= ST_START_0;
                            end if;

                        when others =>
                            state <= ST_DONE;
                    end case;
                end if;
            end if;
        end if;
    end process;

end architecture Behavioral;

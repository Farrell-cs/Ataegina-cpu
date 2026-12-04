library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;

entity tb_audio_system is
end entity tb_audio_system;

architecture sim of tb_audio_system is

    constant CLK_PERIOD : time := 13559 ps; -- ~73.75 MHz cpu_clk

    signal clk         : std_logic := '0';
    signal rst         : std_logic := '1';
    signal sw_mute     : std_logic := '0';
    signal track_sel   : std_logic_vector(1 downto 0) := "00";
    signal mmio_mute   : std_logic := '0';
    signal init_done_o : std_logic;
    signal ac_mclk     : std_logic;
    signal ac_bclk     : std_logic;
    signal ac_pblrc    : std_logic;
    signal ac_pbdat    : std_logic;
    signal ac_muten    : std_logic;
    signal ac_scl      : std_logic;
    signal ac_sda      : std_logic;

    signal slave_ack_en   : std_logic := '0';
    signal i2c_stop_count : integer := 0;
    signal last_i2c_cmd   : std_logic_vector(15 downto 0) := (others => '0');
    signal sim_done       : boolean := false;

begin

    clk <= not clk after CLK_PERIOD / 2 when not sim_done else '0';

    -- Open-drain pull-ups + SSM2603 slave ACK responder
    ac_scl <= 'H';
    ac_sda <= '0' when slave_ack_en = '1' else 'H';

    dut: entity work.Audio_Top
        generic map(
            I2C_CLK_DIV       => 4,
            INIT_DELAY_CYCLES => 16,
            VMID_DELAY_CYCLES => 16,
            STEP_SAMPLES      => 12
        )
        port map(
            clk         => clk,
            rst         => rst,
            sw_mute     => sw_mute,
            track_sel   => track_sel,
            mmio_mute   => mmio_mute,
            init_done_o => init_done_o,
            ac_mclk     => ac_mclk,
            ac_bclk     => ac_bclk,
            ac_pblrc    => ac_pblrc,
            ac_pbdat    => ac_pbdat,
            ac_muten    => ac_muten,
            ac_scl      => ac_scl,
            ac_sda      => ac_sda
        );

    -- I2C Slave Monitor & ACK Responder
    i2c_slave_proc: process(clk)
        variable scl_prev  : std_logic := '1';
        variable sda_prev  : std_logic := '1';
        variable scl_now   : std_logic;
        variable sda_now   : std_logic;
        variable in_frame  : boolean := false;
        variable bit_cnt   : integer range 0 to 8 := 0;
        variable byte_cnt  : integer range 0 to 3 := 0;
        variable cur_byte  : std_logic_vector(7 downto 0) := (others => '0');
        variable cmd_hi    : std_logic_vector(7 downto 0) := (others => '0');
    begin
        if rising_edge(clk) then
            scl_now := to_X01(ac_scl);
            sda_now := to_X01(ac_sda);

            if rst = '1' then
                in_frame       := false;
                bit_cnt        := 0;
                byte_cnt       := 0;
                slave_ack_en   <= '0';
                i2c_stop_count <= 0;
            else
                -- START condition: SDA falls while SCL is high
                if scl_prev = '1' and scl_now = '1' and sda_prev = '1' and sda_now = '0' then
                    in_frame     := true;
                    bit_cnt      := 0;
                    byte_cnt     := 0;
                    cur_byte     := (others => '0');
                    slave_ack_en <= '0';
                -- STOP condition: SDA rises while SCL is high
                elsif scl_prev = '1' and scl_now = '1' and sda_prev = '0' and sda_now = '1' then
                    if in_frame then
                        assert byte_cnt = 3
                            report "I2C STOP received with incomplete byte count: " & integer'image(byte_cnt)
                            severity failure;
                        i2c_stop_count <= i2c_stop_count + 1;
                    end if;
                    in_frame     := false;
                    slave_ack_en <= '0';
                elsif in_frame then
                    -- Sample SDA on rising SCL edge
                    if scl_prev = '0' and scl_now = '1' then
                        if bit_cnt < 8 then
                            cur_byte(7 - bit_cnt) := sda_now;
                            bit_cnt := bit_cnt + 1;
                            if bit_cnt = 8 then
                                if byte_cnt = 0 then
                                    assert cur_byte = X"34"
                                        report "Unexpected I2C slave address byte: 0x" & to_hstring(cur_byte)
                                        severity failure;
                                elsif byte_cnt = 1 then
                                    cmd_hi := cur_byte;
                                elsif byte_cnt = 2 then
                                    last_i2c_cmd <= cmd_hi & cur_byte;
                                end if;
                                byte_cnt := byte_cnt + 1;
                            end if;
                        else
                            -- 9th SCL rising edge: confirm ACK low
                            assert sda_now = '0'
                                report "I2C ACK bit was not low"
                                severity failure;
                            bit_cnt := 0;
                        end if;
                    -- Drive/release ACK on falling SCL edge
                    elsif scl_prev = '1' and scl_now = '0' then
                        if bit_cnt = 8 then
                            slave_ack_en <= '1';
                        else
                            slave_ack_en <= '0';
                        end if;
                    end if;
                end if;
            end if;

            scl_prev := scl_now;
            sda_prev := sda_now;
        end if;
    end process;

    -- Self-checking stimulus & assertions
    stim_proc: process
        type sig_array_t is array (0 to 3) of unsigned(31 downto 0);
        variable track_sigs   : sig_array_t := (others => (others => '0'));
        variable mclk_edges   : integer;
        variable bclk_edges   : integer;
        variable pblrc_edges  : integer;
        variable prev_mclk    : std_logic;
        variable prev_bclk    : std_logic;
        variable prev_pblrc   : std_logic;
        variable saw_zero     : boolean;
        variable saw_one      : boolean;
        variable prev_pbdat   : std_logic;
        variable pbdat_toggle : integer;
        variable wait_cycles  : integer;
        variable frame_sig    : unsigned(31 downto 0);
        variable nonzero_cnt  : integer;
        variable l_word       : std_logic_vector(15 downto 0);
        variable r_word       : std_logic_vector(15 downto 0);

        -- Capture one full I2S stereo frame (16-bit Left + 16-bit Right after 1-BCLK delay)
        procedure capture_i2s_frame(
            variable left_out  : out std_logic_vector(15 downto 0);
            variable right_out : out std_logic_vector(15 downto 0)
        ) is
            variable lv : std_logic_vector(15 downto 0) := (others => '0');
            variable rv : std_logic_vector(15 downto 0) := (others => '0');
        begin
            wait until falling_edge(ac_pblrc);
            -- 1-BCLK I2S delay slot, then 16 data bits (slots 1..16), then 15 zero slots
            wait until rising_edge(ac_bclk);
            for b in 15 downto 0 loop
                wait until rising_edge(ac_bclk);
                lv(b) := ac_pbdat;
            end loop;

            wait until rising_edge(ac_pblrc);
            -- 1-BCLK I2S delay slot, then 16 data bits
            wait until rising_edge(ac_bclk);
            for b in 15 downto 0 loop
                wait until rising_edge(ac_bclk);
                rv(b) := ac_pbdat;
            end loop;

            left_out  := lv;
            right_out := rv;
        end procedure;
    begin
        -- Hold reset for 10 cycles
        rst       <= '1';
        sw_mute   <= '0';
        track_sel <= "00";
        mmio_mute <= '0';
        for i in 1 to 10 loop
            wait until rising_edge(clk);
        end loop;
        assert init_done_o = '0' report "init_done_o must be 0 during reset" severity failure;
        assert ac_muten = '0' report "ac_muten must be 0 during reset" severity failure;
        rst <= '0';

        -- =====================================================================
        -- TEST 1: SSM2603 I2C Initialization (12 commands)
        -- =====================================================================
        wait_cycles := 0;
        while init_done_o = '0' loop
            wait until rising_edge(clk);
            wait_cycles := wait_cycles + 1;
            assert wait_cycles < 40000
                report "Timeout waiting for I2C initialization to complete"
                severity failure;
        end loop;

        for i in 1 to 10 loop
            wait until rising_edge(clk);
        end loop;
        assert i2c_stop_count = 12
            report "Expected 12 completed I2C transactions, got " & integer'image(i2c_stop_count)
            severity failure;
        assert last_i2c_cmd = X"0C27"
            report "Expected final I2C command 0x0C27 (R6 OUTPD=0), got 0x" & to_hstring(last_i2c_cmd)
            severity failure;
        assert ac_muten = '1'
            report "Expected ac_muten = 1 after init_done with sw_mute=0"
            severity failure;
        report "PASS [Test 1]: SSM2603 I2C Init completed 12 commands, init_done=1, ac_muten=1" severity note;

        -- =====================================================================
        -- TEST 2: Clock Division Verification (2 full frames = 3072 clk cycles)
        -- =====================================================================
        wait until falling_edge(ac_pblrc);
        prev_mclk   := ac_mclk;
        prev_bclk   := ac_bclk;
        prev_pblrc  := ac_pblrc;
        mclk_edges  := 0;
        bclk_edges  := 0;
        pblrc_edges := 0;

        for i in 1 to 3072 loop
            wait until rising_edge(clk);
            if prev_mclk = '0' and ac_mclk = '1' then
                mclk_edges := mclk_edges + 1;
            end if;
            if prev_bclk = '0' and ac_bclk = '1' then
                bclk_edges := bclk_edges + 1;
            end if;
            if prev_pblrc = '0' and ac_pblrc = '1' then
                pblrc_edges := pblrc_edges + 1;
            end if;
            prev_mclk  := ac_mclk;
            prev_bclk  := ac_bclk;
            prev_pblrc := ac_pblrc;
        end loop;

        assert mclk_edges = 512
            report "Expected 512 MCLK rising edges over 2 frames, got " & integer'image(mclk_edges)
            severity failure;
        assert bclk_edges = 128
            report "Expected 128 BCLK rising edges over 2 frames, got " & integer'image(bclk_edges)
            severity failure;
        assert pblrc_edges = 2
            report "Expected 2 PBLRC rising edges over 2 frames, got " & integer'image(pblrc_edges)
            severity failure;
        report "PASS [Test 2]: Clock ratios verified (MCLK=256x, BCLK=64x, PBLRC=1x fs)" severity note;

        -- =====================================================================
        -- TEST 3: I2S Output Waveform Toggling
        -- =====================================================================
        saw_zero     := false;
        saw_one      := false;
        pbdat_toggle := 0;
        wait until rising_edge(ac_bclk);
        prev_pbdat := ac_pbdat;

        for i in 1 to 256 loop
            wait until rising_edge(ac_bclk);
            if ac_pbdat = '0' then
                saw_zero := true;
            elsif ac_pbdat = '1' then
                saw_one := true;
            end if;
            if ac_pbdat /= prev_pbdat then
                pbdat_toggle := pbdat_toggle + 1;
            end if;
            prev_pbdat := ac_pbdat;
        end loop;

        assert saw_zero and saw_one and pbdat_toggle > 10
            report "I2S ac_pbdat failed toggling check (toggles=" & integer'image(pbdat_toggle) & ")"
            severity failure;
        report "PASS [Test 3]: I2S ac_pbdat active toggling verified (" & integer'image(pbdat_toggle) & " toggles)" severity note;

        -- =====================================================================
        -- TEST 4: Game State / Track Transitions (Tracks 0..3 distinct audio)
        -- =====================================================================
        for t in 0 to 3 loop
            track_sel <= std_logic_vector(to_unsigned(t, 2));
            -- Allow 2 frames for track reset and first sample propagation
            capture_i2s_frame(l_word, r_word);
            capture_i2s_frame(l_word, r_word);

            frame_sig   := (others => '0');
            nonzero_cnt := 0;
            for f in 0 to 23 loop
                capture_i2s_frame(l_word, r_word);
                if signed(l_word) /= 0 or signed(r_word) /= 0 then
                    nonzero_cnt := nonzero_cnt + 1;
                end if;
                frame_sig := rotate_left(frame_sig, 5) xor
                             (unsigned(resize(signed(l_word), 32)) +
                              rotate_left(unsigned(resize(signed(r_word), 32)), 16) +
                              to_unsigned(f + 1, 32));
            end loop;

            assert nonzero_cnt >= 16
                report "Track " & integer'image(t) & " produced insufficient active frames: " & integer'image(nonzero_cnt)
                severity failure;
            track_sigs(t) := frame_sig;
            report "Track " & integer'image(t) & " signature = 0x" & to_hstring(frame_sig) &
                   " (active frames=" & integer'image(nonzero_cnt) & "/24)" severity note;
        end loop;

        for i in 0 to 2 loop
            for j in i + 1 to 3 loop
                assert track_sigs(i) /= track_sigs(j)
                    report "Track " & integer'image(i) & " and Track " & integer'image(j) & " produced identical signatures!"
                    severity failure;
            end loop;
        end loop;
        report "PASS [Test 4]: All 4 game tracks produce distinct non-zero chiptune waveforms" severity note;

        -- =====================================================================
        -- TEST 5: Hardware Mute Switch Toggle (sw_mute)
        -- =====================================================================
        sw_mute <= '1';
        for i in 1 to 10 loop
            wait until rising_edge(clk);
        end loop;
        assert ac_muten = '0'
            report "Expected ac_muten = 0 when sw_mute = 1"
            severity failure;

        -- Wait 2 full frames for already-latched I2S word to drain
        capture_i2s_frame(l_word, r_word);
        capture_i2s_frame(l_word, r_word);
        -- Assert next full frame outputs exact zero on both Left and Right channels
        capture_i2s_frame(l_word, r_word);
        assert signed(l_word) = 0 and signed(r_word) = 0 and ac_muten = '0'
            report "Expected muted I2S output 0/0, got L=0x" & to_hstring(l_word) & " R=0x" & to_hstring(r_word)
            severity failure;

        -- Unmute and verify audio resumes
        sw_mute <= '0';
        for i in 1 to 10 loop
            wait until rising_edge(clk);
        end loop;
        assert ac_muten = '1'
            report "Expected ac_muten = 1 after sw_mute cleared"
            severity failure;

        nonzero_cnt := 0;
        for f in 0 to 5 loop
            capture_i2s_frame(l_word, r_word);
            if signed(l_word) /= 0 or signed(r_word) /= 0 then
                nonzero_cnt := nonzero_cnt + 1;
            end if;
        end loop;
        assert nonzero_cnt > 0
            report "Audio did not resume after unmuting sw_mute"
            severity failure;
        report "PASS [Test 5]: Hardware mute toggle verified (silenced when sw_mute=1, resumed when sw_mute=0)" severity note;

        report "ALL AUDIO SYSTEM TESTS PASSED" severity note;
        sim_done <= true;
        wait;
    end process;

end architecture sim;

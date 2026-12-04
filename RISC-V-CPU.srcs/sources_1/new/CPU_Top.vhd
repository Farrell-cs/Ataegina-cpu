library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;
use work.Constants.ALL;

entity CPU_Top is
    generic(
        IMEM_WORDS : integer := 1024;
        DMEM_WORDS : integer := 1024
    );
    port(
        clk           : in  std_logic;
        rst           : in  std_logic;
        btn           : in  std_logic_vector(2 downto 0) := "000";
        uart_rx       : in  std_logic := '1';
        led           : out std_logic_vector(3 downto 0);
        sw_mute       : in  std_logic := '0';
        ac_mclk       : out std_logic;
        ac_bclk       : out std_logic;
        ac_pblrc      : out std_logic;
        ac_pbdat      : out std_logic;
        ac_muten      : out std_logic;
        ac_scl        : inout std_logic := 'Z';
        ac_sda        : inout std_logic := 'Z';
        hdmi_clk_p    : out std_logic;
        hdmi_clk_n    : out std_logic;
        hdmi_data_p   : out std_logic_vector(2 downto 0);
        hdmi_data_n   : out std_logic_vector(2 downto 0);
        -- AXI4 Master port for DDR3 access (0x10000000 - 0x1FFFFFFF)
        cpu_clk_o     : out std_logic;
        cpu_rst_o     : out std_logic;
        m_axi_awaddr  : out std_logic_vector(31 downto 0);
        m_axi_awlen   : out std_logic_vector(7 downto 0);
        m_axi_awsize  : out std_logic_vector(2 downto 0);
        m_axi_awburst : out std_logic_vector(1 downto 0);
        m_axi_awvalid : out std_logic;
        m_axi_awready : in  std_logic := '0';
        m_axi_wdata   : out std_logic_vector(31 downto 0);
        m_axi_wstrb   : out std_logic_vector(3 downto 0);
        m_axi_wlast   : out std_logic;
        m_axi_wvalid  : out std_logic;
        m_axi_wready  : in  std_logic := '0';
        m_axi_bresp   : in  std_logic_vector(1 downto 0) := "00";
        m_axi_bvalid  : in  std_logic := '0';
        m_axi_bready  : out std_logic;
        m_axi_araddr  : out std_logic_vector(31 downto 0);
        m_axi_arlen   : out std_logic_vector(7 downto 0);
        m_axi_arsize  : out std_logic_vector(2 downto 0);
        m_axi_arburst : out std_logic_vector(1 downto 0);
        m_axi_arvalid : out std_logic;
        m_axi_arready : in  std_logic := '0';
        m_axi_rdata   : in  std_logic_vector(31 downto 0) := (others => '0');
        m_axi_rresp   : in  std_logic_vector(1 downto 0) := "00";
        m_axi_rlast   : in  std_logic := '1';
        m_axi_rvalid  : in  std_logic := '0';
        m_axi_rready  : out std_logic
    );
end entity CPU_Top;

architecture Structural of CPU_Top is

    constant NOP_INSTR : std_logic_vector(WORD_WIDTH - 1 downto 0) := X"00000013";

    -- Clock & Reset
    signal cpu_clk       : std_logic;
    signal pll_locked    : std_logic;
    signal cpu_rst       : std_logic;
    signal rst_sync      : std_logic_vector(1 downto 0) := "11";

    -- Global Stall / Hazard Control
    signal div_stall      : std_logic;
    signal axi_stall      : std_logic;
    signal global_stall   : std_logic;
    signal load_use_stall : std_logic;
    signal pc_en          : std_logic;
    signal axi_ifetch_adv : std_logic;
    signal axi_dmem_adv   : std_logic;

    -- ================= IF STAGE =================
    signal pc_in           : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal pc_out          : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal pc_plus_4       : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal const_four      : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal imem_instr      : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal if_instr        : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal pc_in_ddr       : std_logic;
    signal axi_ifetch_req  : std_logic;
    signal axi_ifetch_data : std_logic_vector(WORD_WIDTH - 1 downto 0);

    -- ================= IF/ID REGISTER =================
    signal if_id_pc        : std_logic_vector(WORD_WIDTH - 1 downto 0) := (others => '0');
    signal if_id_pc_plus_4 : std_logic_vector(WORD_WIDTH - 1 downto 0) := (others => '0');
    signal if_id_instr     : std_logic_vector(WORD_WIDTH - 1 downto 0) := NOP_INSTR;

    -- ================= ID STAGE =================
    signal id_opcode       : std_logic_vector(6 downto 0);
    signal id_rd           : std_logic_vector(REG_ADDR_WIDTH - 1 downto 0);
    signal id_funct3       : std_logic_vector(2 downto 0);
    signal id_rs1          : std_logic_vector(REG_ADDR_WIDTH - 1 downto 0);
    signal id_rs2          : std_logic_vector(REG_ADDR_WIDTH - 1 downto 0);
    signal id_funct7_b5    : std_logic;
    signal id_funct7_b0    : std_logic;

    signal id_branch       : std_logic;
    signal id_mem_read     : std_logic;
    signal id_mem_to_reg   : std_logic;
    signal id_alu_op       : std_logic_vector(2 downto 0);
    signal id_mem_write    : std_logic;
    signal id_alu_src      : std_logic;
    signal id_reg_write    : std_logic;
    signal id_jump         : std_logic;
    signal id_jalr         : std_logic;
    signal id_auipc        : std_logic;

    signal id_rs1_data     : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal id_rs2_data     : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal id_imm          : std_logic_vector(WORD_WIDTH - 1 downto 0);

    -- ================= ID/EX REGISTER =================
    signal id_ex_pc        : std_logic_vector(WORD_WIDTH - 1 downto 0) := (others => '0');
    signal id_ex_pc_plus_4 : std_logic_vector(WORD_WIDTH - 1 downto 0) := (others => '0');
    signal id_ex_rs1_data  : std_logic_vector(WORD_WIDTH - 1 downto 0) := (others => '0');
    signal id_ex_rs2_data  : std_logic_vector(WORD_WIDTH - 1 downto 0) := (others => '0');
    signal id_ex_imm       : std_logic_vector(WORD_WIDTH - 1 downto 0) := (others => '0');
    signal id_ex_rs1       : std_logic_vector(REG_ADDR_WIDTH - 1 downto 0) := (others => '0');
    signal id_ex_rs2       : std_logic_vector(REG_ADDR_WIDTH - 1 downto 0) := (others => '0');
    signal id_ex_rd        : std_logic_vector(REG_ADDR_WIDTH - 1 downto 0) := (others => '0');
    signal id_ex_funct3    : std_logic_vector(2 downto 0) := (others => '0');
    signal id_ex_funct7_b5 : std_logic := '0';
    signal id_ex_funct7_b0 : std_logic := '0';

    signal id_ex_branch     : std_logic := '0';
    signal id_ex_mem_read   : std_logic := '0';
    signal id_ex_mem_to_reg : std_logic := '0';
    signal id_ex_alu_op     : std_logic_vector(2 downto 0) := ALUOP_LOAD_STORE;
    signal id_ex_mem_write  : std_logic := '0';
    signal id_ex_alu_src    : std_logic := '0';
    signal id_ex_reg_write  : std_logic := '0';
    signal id_ex_jump       : std_logic := '0';
    signal id_ex_jalr       : std_logic := '0';
    signal id_ex_auipc      : std_logic := '0';

    -- ================= EX STAGE =================
    signal forward_a       : std_logic_vector(1 downto 0);
    signal forward_b       : std_logic_vector(1 downto 0);
    signal ex_rs1_fwd      : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal ex_rs2_fwd      : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal alu_in_1        : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal alu_in_2        : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal alu_ctrl        : std_logic_vector(4 downto 0);
    signal alu_result      : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal div_result      : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal ex_result       : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal is_div_op       : std_logic;
    signal zero            : std_logic;

    signal jump_base       : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal branch_sum      : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal branch_target   : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal pc_src_ex       : std_logic;

    -- ================= EX/MEM REGISTER =================
    signal ex_mem_exec_result : std_logic_vector(WORD_WIDTH - 1 downto 0) := (others => '0');
    signal ex_mem_rs2_data    : std_logic_vector(WORD_WIDTH - 1 downto 0) := (others => '0');
    signal ex_mem_rd          : std_logic_vector(REG_ADDR_WIDTH - 1 downto 0) := (others => '0');
    signal ex_mem_funct3      : std_logic_vector(2 downto 0) := (others => '0');
    signal ex_mem_mem_read    : std_logic := '0';
    signal ex_mem_mem_to_reg  : std_logic := '0';
    signal ex_mem_mem_write   : std_logic := '0';
    signal ex_mem_reg_write   : std_logic := '0';

    -- ================= MEM STAGE =================
    signal dmem_in_ddr     : std_logic;
    signal axi_dmem_req    : std_logic;
    signal axi_dmem_rdata  : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal dmem_write      : std_logic;
    signal dmem_read       : std_logic;
    signal dmem_read_data  : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal mem_read_data   : std_logic_vector(WORD_WIDTH - 1 downto 0);

    signal vram_we         : std_logic;
    signal vram_addr       : std_logic_vector(15 downto 0);
    signal vram_din        : std_logic_vector(7 downto 0);
    signal vram_dout       : std_logic_vector(7 downto 0);

    -- ================= MEM/WB REGISTER =================
    signal mem_wb_exec_result : std_logic_vector(WORD_WIDTH - 1 downto 0) := (others => '0');
    signal mem_wb_read_data   : std_logic_vector(WORD_WIDTH - 1 downto 0) := (others => '0');
    signal mem_wb_rd          : std_logic_vector(REG_ADDR_WIDTH - 1 downto 0) := (others => '0');
    signal mem_wb_mem_to_reg  : std_logic := '0';
    signal mem_wb_reg_write   : std_logic := '0';

    -- ================= WB STAGE =================
    signal wb_write_data      : std_logic_vector(WORD_WIDTH - 1 downto 0);
    signal wb_reg_write_eff   : std_logic;

    -- Peripherals / Board I/O
    signal ms_prescaler  : integer range 0 to 73749 := 0;
    signal ms_counter    : unsigned(31 downto 0) := (others => '0');
    signal btn_meta      : std_logic_vector(2 downto 0) := "000";
    signal btn_sync      : std_logic_vector(2 downto 0) := "000";
    signal loader_active : std_logic := '0';
    signal loader_we     : std_logic := '0';
    signal loader_addr   : std_logic_vector(31 downto 0) := (others => '0');
    signal loader_wdata  : std_logic_vector(31 downto 0) := (others => '0');
    signal heartbeat_cnt : unsigned(25 downto 0) := (others => '0');

    -- Audio Subsystem Control (PC-range game detection + MMIO 0x80020000..0x8002000C)
    signal auto_track_sel  : std_logic_vector(1 downto 0) := "00";
    signal audio_mmio_ctrl : std_logic_vector(4 downto 0) := "00000"; -- [1:0]=track, [2]=mute, [3]=override, [4]=pcm_mode
    signal audio_track_sel : std_logic_vector(1 downto 0);
    signal audio_init_done : std_logic;
    signal audio_mmio_wr   : std_logic;
    signal pcm_wr_en       : std_logic;
    signal pcm_flush       : std_logic;
    signal pcm_full        : std_logic;
    signal pcm_empty       : std_logic;
    signal pcm_half_empty  : std_logic;
    signal pcm_count       : unsigned(10 downto 0);

begin

    -- Hold CPU in reset until PLL locks and rst button is released
    process(cpu_clk, pll_locked, rst)
    begin
        if pll_locked = '0' or rst = '1' then
            rst_sync <= "11";
        elsif rising_edge(cpu_clk) then
            rst_sync <= rst_sync(0) & '0';
        end if;
    end process;
    cpu_rst <= rst_sync(1) or loader_active;

    u_uart_loader: entity work.UART_Program_Loader
        generic map(
            CLK_FREQ_HZ => 73750000,
            BAUD_RATE   => 115200
        )
        port map(
            clk           => cpu_clk,
            rst           => rst,
            rx            => uart_rx,
            loader_active => loader_active,
            imem_we       => loader_we,
            imem_addr     => loader_addr,
            imem_wdata    => loader_wdata
        );

    cpu_clk_o      <= cpu_clk;
    cpu_rst_o      <= cpu_rst;

    -- Global stall freezes all 5 stages; load-use stalls only IF & ID (unless EX takes a branch/jump)
    global_stall   <= div_stall or axi_stall;
    pc_en          <= (not global_stall) and ((not load_use_stall) or pc_src_ex);
    axi_ifetch_adv <= (not div_stall) and ((not load_use_stall) or pc_src_ex);
    axi_dmem_adv   <= not div_stall;
    const_four     <= X"00000004";

    -- =========================================================================
    -- STAGE 1: IF (Instruction Fetch)
    -- =========================================================================
    u_mux_pc_src: entity work.Mux2
        port map(
            in_0    => pc_plus_4,
            in_1    => branch_target,
            sel     => pc_src_ex,
            mux_out => pc_in
        );

    u_pc: entity work.PC
        port map(
            clk    => cpu_clk,
            rst    => cpu_rst,
            en     => pc_en,
            pc_in  => pc_in,
            pc_out => pc_out
        );

    u_add_pc_4: entity work.Adder
        port map(
            in_a => pc_out,
            in_b => const_four,
            sum  => pc_plus_4
        );

    u_imem: entity work.Instruction_Memory
        generic map(
            IMEM_WORDS => IMEM_WORDS
        )
        port map(
            clk           => cpu_clk,
            write_en      => loader_we,
            write_address => loader_addr,
            write_data    => loader_wdata,
            read_address  => pc_out,
            instruction   => imem_instr
        );

    pc_in_ddr      <= '1' when pc_out(31 downto 28) = "0001" else '0';
    axi_ifetch_req <= pc_in_ddr and (not cpu_rst);
    if_instr       <= axi_ifetch_data when pc_in_ddr = '1' else imem_instr;

    -- IF/ID Pipeline Register
    process(cpu_clk)
    begin
        if rising_edge(cpu_clk) then
            if cpu_rst = '1' then
                if_id_pc        <= (others => '0');
                if_id_pc_plus_4 <= (others => '0');
                if_id_instr     <= NOP_INSTR;
            elsif global_stall = '0' then
                if pc_src_ex = '1' then
                    if_id_pc        <= (others => '0');
                    if_id_pc_plus_4 <= (others => '0');
                    if_id_instr     <= NOP_INSTR;
                elsif load_use_stall = '0' then
                    if_id_pc        <= pc_out;
                    if_id_pc_plus_4 <= pc_plus_4;
                    if_id_instr     <= if_instr;
                end if;
            end if;
        end if;
    end process;

    -- =========================================================================
    -- STAGE 2: ID (Instruction Decode & Register Read)
    -- =========================================================================
    id_opcode    <= if_id_instr(6 downto 0);
    id_rd        <= if_id_instr(11 downto 7);
    id_funct3    <= if_id_instr(14 downto 12);
    id_rs1       <= if_id_instr(19 downto 15);
    id_rs2       <= if_id_instr(24 downto 20);
    id_funct7_b5 <= if_id_instr(30);
    id_funct7_b0 <= if_id_instr(25);

    u_control: entity work.Control
        port map(
            opcode     => id_opcode,
            branch     => id_branch,
            mem_read   => id_mem_read,
            mem_to_reg => id_mem_to_reg,
            alu_op     => id_alu_op,
            mem_write  => id_mem_write,
            alu_src    => id_alu_src,
            reg_write  => id_reg_write,
            jump       => id_jump,
            jalr       => id_jalr,
            auipc      => id_auipc
        );

    u_registers: entity work.Registers
        port map(
            clk         => cpu_clk,
            rst         => cpu_rst,
            reg_write   => wb_reg_write_eff,
            read_reg_1  => id_rs1,
            read_reg_2  => id_rs2,
            write_reg   => mem_wb_rd,
            write_data  => wb_write_data,
            read_data_1 => id_rs1_data,
            read_data_2 => id_rs2_data
        );

    u_imm_gen: entity work.Imm_Gen
        port map(
            instruction => if_id_instr,
            imm_out     => id_imm
        );

    u_hazard: entity work.Hazard_Unit
        port map(
            id_ex_mem_read => id_ex_mem_read,
            id_ex_rd       => id_ex_rd,
            if_id_rs1      => id_rs1,
            if_id_rs2      => id_rs2,
            load_use_stall => load_use_stall
        );

    -- ID/EX Pipeline Register
    process(cpu_clk)
    begin
        if rising_edge(cpu_clk) then
            if cpu_rst = '1' then
                id_ex_pc         <= (others => '0');
                id_ex_pc_plus_4  <= (others => '0');
                id_ex_rs1_data   <= (others => '0');
                id_ex_rs2_data   <= (others => '0');
                id_ex_imm        <= (others => '0');
                id_ex_rs1        <= (others => '0');
                id_ex_rs2        <= (others => '0');
                id_ex_rd         <= (others => '0');
                id_ex_funct3     <= (others => '0');
                id_ex_funct7_b5  <= '0';
                id_ex_funct7_b0  <= '0';
                id_ex_branch     <= '0';
                id_ex_mem_read   <= '0';
                id_ex_mem_to_reg <= '0';
                id_ex_alu_op     <= ALUOP_LOAD_STORE;
                id_ex_mem_write  <= '0';
                id_ex_alu_src    <= '0';
                id_ex_reg_write  <= '0';
                id_ex_jump       <= '0';
                id_ex_jalr       <= '0';
                id_ex_auipc      <= '0';
            elsif global_stall = '0' then
                if pc_src_ex = '1' or load_use_stall = '1' then
                    -- Flush into NOP bubble
                    id_ex_rs1        <= (others => '0');
                    id_ex_rs2        <= (others => '0');
                    id_ex_rd         <= (others => '0');
                    id_ex_funct3     <= (others => '0');
                    id_ex_funct7_b5  <= '0';
                    id_ex_funct7_b0  <= '0';
                    id_ex_branch     <= '0';
                    id_ex_mem_read   <= '0';
                    id_ex_mem_to_reg <= '0';
                    id_ex_alu_op     <= ALUOP_LOAD_STORE;
                    id_ex_mem_write  <= '0';
                    id_ex_alu_src    <= '0';
                    id_ex_reg_write  <= '0';
                    id_ex_jump       <= '0';
                    id_ex_jalr       <= '0';
                    id_ex_auipc      <= '0';
                else
                    id_ex_pc         <= if_id_pc;
                    id_ex_pc_plus_4  <= if_id_pc_plus_4;
                    id_ex_rs1_data   <= id_rs1_data;
                    id_ex_rs2_data   <= id_rs2_data;
                    id_ex_imm        <= id_imm;
                    id_ex_rs1        <= id_rs1;
                    id_ex_rs2        <= id_rs2;
                    id_ex_rd         <= id_rd;
                    id_ex_funct3     <= id_funct3;
                    id_ex_funct7_b5  <= id_funct7_b5;
                    id_ex_funct7_b0  <= id_funct7_b0;
                    id_ex_branch     <= id_branch;
                    id_ex_mem_read   <= id_mem_read;
                    id_ex_mem_to_reg <= id_mem_to_reg;
                    id_ex_alu_op     <= id_alu_op;
                    id_ex_mem_write  <= id_mem_write;
                    id_ex_alu_src    <= id_alu_src;
                    id_ex_reg_write  <= id_reg_write;
                    id_ex_jump       <= id_jump;
                    id_ex_jalr       <= id_jalr;
                    id_ex_auipc      <= id_auipc;
                end if;
            end if;
        end if;
    end process;

    -- =========================================================================
    -- STAGE 3: EX (Execute, Forwarding, Branch/Jump Resolution)
    -- =========================================================================
    u_forwarding: entity work.Forwarding_Unit
        port map(
            id_ex_rs1        => id_ex_rs1,
            id_ex_rs2        => id_ex_rs2,
            ex_mem_reg_write => ex_mem_reg_write,
            ex_mem_rd        => ex_mem_rd,
            mem_wb_reg_write => mem_wb_reg_write,
            mem_wb_rd        => mem_wb_rd,
            forward_a        => forward_a,
            forward_b        => forward_b
        );

    ex_rs1_fwd <= ex_mem_exec_result when forward_a = "10" else
                  wb_write_data      when forward_a = "01" else
                  id_ex_rs1_data;

    ex_rs2_fwd <= ex_mem_exec_result when forward_b = "10" else
                  wb_write_data      when forward_b = "01" else
                  id_ex_rs2_data;

    u_mux_alu_a: entity work.Mux2
        port map(
            in_0    => ex_rs1_fwd,
            in_1    => id_ex_pc,
            sel     => id_ex_auipc,
            mux_out => alu_in_1
        );

    u_mux_alu_src: entity work.Mux2
        port map(
            in_0    => ex_rs2_fwd,
            in_1    => id_ex_imm,
            sel     => id_ex_alu_src,
            mux_out => alu_in_2
        );

    u_alu_control: entity work.ALU_Control
        port map(
            alu_op    => id_ex_alu_op,
            funct3    => id_ex_funct3,
            funct7_b5 => id_ex_funct7_b5,
            funct7_b0 => id_ex_funct7_b0,
            alu_ctrl  => alu_ctrl
        );

    u_alu: entity work.ALU
        port map(
            in_1       => alu_in_1,
            in_2       => alu_in_2,
            alu_ctrl   => alu_ctrl,
            zero       => zero,
            alu_result => alu_result
        );

    u_div_unit: entity work.Div_Unit
        port map(
            clk        => cpu_clk,
            rst        => cpu_rst,
            advance    => not axi_stall,
            alu_ctrl   => alu_ctrl,
            in_1       => alu_in_1,
            in_2       => alu_in_2,
            is_div_op  => is_div_op,
            stall      => div_stall,
            div_result => div_result
        );

    -- Latch PC+4 for JAL/JALR here so EX/MEM -> EX forwarding works for link registers too
    ex_result <= id_ex_pc_plus_4 when id_ex_jump = '1' else
                 div_result      when is_div_op = '1'  else
                 alu_result;

    u_mux_jump_base: entity work.Mux2
        port map(
            in_0    => id_ex_pc,
            in_1    => ex_rs1_fwd,
            sel     => id_ex_jalr,
            mux_out => jump_base
        );

    u_add_branch: entity work.Adder
        port map(
            in_a => jump_base,
            in_b => id_ex_imm,
            sum  => branch_sum
        );

    -- RISC-V JALR clears bit 0 of the computed target address
    branch_target <= branch_sum(WORD_WIDTH - 1 downto 1) & '0' when id_ex_jalr = '1' else
                     branch_sum;

    u_branch_and: entity work.Branch_And
        port map(
            branch => id_ex_branch,
            jump   => id_ex_jump,
            funct3 => id_ex_funct3,
            zero   => zero,
            pc_src => pc_src_ex
        );

    -- EX/MEM Pipeline Register
    process(cpu_clk)
    begin
        if rising_edge(cpu_clk) then
            if cpu_rst = '1' then
                ex_mem_exec_result <= (others => '0');
                ex_mem_rs2_data    <= (others => '0');
                ex_mem_rd          <= (others => '0');
                ex_mem_funct3      <= (others => '0');
                ex_mem_mem_read    <= '0';
                ex_mem_mem_to_reg  <= '0';
                ex_mem_mem_write   <= '0';
                ex_mem_reg_write   <= '0';
            elsif global_stall = '0' then
                ex_mem_exec_result <= ex_result;
                ex_mem_rs2_data    <= ex_rs2_fwd;
                ex_mem_rd          <= id_ex_rd;
                ex_mem_funct3      <= id_ex_funct3;
                ex_mem_mem_read    <= id_ex_mem_read;
                ex_mem_mem_to_reg  <= id_ex_mem_to_reg;
                ex_mem_mem_write   <= id_ex_mem_write;
                ex_mem_reg_write   <= id_ex_reg_write;
            end if;
        end if;
    end process;

    -- =========================================================================
    -- STAGE 4: MEM (Data Memory, VRAM, MMIO, AXI4 DDR3)
    -- =========================================================================
    dmem_in_ddr  <= '1' when ex_mem_exec_result(31 downto 28) = "0001" else '0';
    axi_dmem_req <= dmem_in_ddr and (ex_mem_mem_read or ex_mem_mem_write) and (not cpu_rst);

    dmem_write <= ex_mem_mem_write when (ex_mem_exec_result(31) = '0' and dmem_in_ddr = '0' and global_stall = '0') else '0';
    dmem_read  <= ex_mem_mem_read  when (ex_mem_exec_result(31) = '0' and dmem_in_ddr = '0') else '0';

    vram_we   <= ex_mem_mem_write when (ex_mem_exec_result(31) = '1' and ex_mem_exec_result(17) = '0' and ex_mem_exec_result(16) = '0' and cpu_rst = '0' and global_stall = '0') else '0';
    vram_addr <= ex_mem_exec_result(15 downto 0);
    vram_din  <= ex_mem_rs2_data(7 downto 0);

    process(cpu_clk)
    begin
        if rising_edge(cpu_clk) then
            btn_meta <= btn;
            btn_sync <= btn_meta;
            if cpu_rst = '1' then
                ms_prescaler <= 0;
                ms_counter   <= (others => '0');
            elsif ms_prescaler = 73749 then
                ms_prescaler <= 0;
                ms_counter   <= ms_counter + 1;
            else
                ms_prescaler <= ms_prescaler + 1;
            end if;
        end if;
    end process;

    process(ex_mem_exec_result, dmem_read_data, vram_dout, btn_sync, ms_counter, audio_mmio_ctrl,
            pcm_count, pcm_half_empty, pcm_empty, pcm_full, dmem_in_ddr, axi_dmem_rdata)
    begin
        if ex_mem_exec_result(31) = '1' then
            if ex_mem_exec_result(17) = '1' then
                if ex_mem_exec_result(3 downto 2) = "01" then
                    mem_read_data <= "00000" & std_logic_vector(pcm_count) & "0000000000000" &
                                     pcm_half_empty & pcm_empty & pcm_full;
                else
                    mem_read_data <= (31 downto 5 => '0') & audio_mmio_ctrl;
                end if;
            elsif ex_mem_exec_result(16) = '1' then
                if ex_mem_exec_result(2) = '1' then
                    mem_read_data <= std_logic_vector(ms_counter);
                else
                    mem_read_data <= X"0000000" & '0' & btn_sync;
                end if;
            else
                mem_read_data <= X"000000" & vram_dout;
            end if;
        elsif dmem_in_ddr = '1' then
            mem_read_data <= axi_dmem_rdata;
        else
            mem_read_data <= dmem_read_data;
        end if;
    end process;

    u_axi_master: entity work.AXI4_Master
        port map(
            clk            => cpu_clk,
            rst            => cpu_rst,
            ifetch_advance => axi_ifetch_adv,
            dmem_advance   => axi_dmem_adv,
            ifetch_req     => axi_ifetch_req,
            ifetch_addr    => pc_out,
            ifetch_data    => axi_ifetch_data,
            dmem_req       => axi_dmem_req,
            dmem_we        => ex_mem_mem_write,
            dmem_funct3    => ex_mem_funct3,
            dmem_addr      => ex_mem_exec_result,
            dmem_wdata     => ex_mem_rs2_data,
            dmem_rdata     => axi_dmem_rdata,
            stall          => axi_stall,
            m_axi_awaddr   => m_axi_awaddr,
            m_axi_awlen    => m_axi_awlen,
            m_axi_awsize   => m_axi_awsize,
            m_axi_awburst  => m_axi_awburst,
            m_axi_awvalid  => m_axi_awvalid,
            m_axi_awready  => m_axi_awready,
            m_axi_wdata    => m_axi_wdata,
            m_axi_wstrb    => m_axi_wstrb,
            m_axi_wlast    => m_axi_wlast,
            m_axi_wvalid   => m_axi_wvalid,
            m_axi_wready   => m_axi_wready,
            m_axi_bresp    => m_axi_bresp,
            m_axi_bvalid   => m_axi_bvalid,
            m_axi_bready   => m_axi_bready,
            m_axi_araddr   => m_axi_araddr,
            m_axi_arlen    => m_axi_arlen,
            m_axi_arsize   => m_axi_arsize,
            m_axi_arburst  => m_axi_arburst,
            m_axi_arvalid  => m_axi_arvalid,
            m_axi_arready  => m_axi_arready,
            m_axi_rdata    => m_axi_rdata,
            m_axi_rresp    => m_axi_rresp,
            m_axi_rlast    => m_axi_rlast,
            m_axi_rvalid   => m_axi_rvalid,
            m_axi_rready   => m_axi_rready
        );

    u_dmem: entity work.Data_Memory
        generic map(
            DMEM_WORDS => DMEM_WORDS
        )
        port map(
            clk        => cpu_clk,
            rst        => cpu_rst,
            mem_read   => dmem_read,
            mem_write  => dmem_write,
            funct3     => ex_mem_funct3,
            address    => ex_mem_exec_result,
            write_data => ex_mem_rs2_data,
            read_data  => dmem_read_data
        );

    u_hdmi: entity work.HDMI_Controller
        generic map(
            SERIES6 => false
        )
        port map(
            clk_125mhz => clk,
            rst        => rst,
            clk_cpu_o  => cpu_clk,
            pll_locked => pll_locked,
            vram_we    => vram_we,
            vram_addr  => vram_addr,
            vram_din   => vram_din,
            vram_dout  => vram_dout,
            clk_p      => hdmi_clk_p,
            clk_n      => hdmi_clk_n,
            data_p     => hdmi_data_p,
            data_n     => hdmi_data_n
        );

    -- Automatic track selection by active PC memory slot + MMIO 0x80020000..0x8002000C
    audio_mmio_wr <= '1' when (ex_mem_mem_write = '1' and ex_mem_exec_result(31) = '1' and
                               ex_mem_exec_result(17) = '1' and cpu_rst = '0' and global_stall = '0')
                     else '0';
    pcm_wr_en     <= audio_mmio_wr when ex_mem_exec_result(3 downto 2) = "10" else '0';
    pcm_flush     <= audio_mmio_wr when (ex_mem_exec_result(3 downto 2) = "11" and ex_mem_rs2_data(0) = '1') else '0';

    process(cpu_clk)
    begin
        if rising_edge(cpu_clk) then
            if cpu_rst = '1' then
                auto_track_sel  <= "00";
                audio_mmio_ctrl <= "00000";
            else
                if pc_out(31 downto 24) = X"12" then
                    auto_track_sel <= "01"; -- DOOM
                else
                    case pc_out(31 downto 20) is
                        when X"000" | X"100" | X"101" =>
                            auto_track_sel <= "00"; -- Boot / Ataegina OS Menu
                        when X"104" | X"105" =>
                            auto_track_sel <= "01"; -- Raycaster
                        when X"10A" | X"10B" | X"10C" | X"10D" =>
                            auto_track_sel <= "10"; -- GBC / Game Boy
                        when X"102" | X"103" | X"106" | X"107" | X"108" | X"109" =>
                            auto_track_sel <= "11"; -- Pong / Mandelbrot / Bad Apple
                        when others =>
                            null;
                    end case;
                end if;

                if audio_mmio_wr = '1' and ex_mem_exec_result(3 downto 2) = "00" then
                    audio_mmio_ctrl <= ex_mem_rs2_data(4 downto 0);
                end if;
            end if;
        end if;
    end process;

    audio_track_sel <= audio_mmio_ctrl(1 downto 0) when audio_mmio_ctrl(3) = '1' else auto_track_sel;

    u_audio: entity work.Audio_Top
        port map(
            clk              => cpu_clk,
            rst              => cpu_rst,
            sw_mute          => sw_mute,
            track_sel        => audio_track_sel,
            mmio_mute        => audio_mmio_ctrl(2),
            pcm_mode_i       => audio_mmio_ctrl(4),
            pcm_wr_en_i      => pcm_wr_en,
            pcm_wr_data_i    => ex_mem_rs2_data,
            pcm_flush_i      => pcm_flush,
            pcm_full_o       => pcm_full,
            pcm_empty_o      => pcm_empty,
            pcm_half_empty_o => pcm_half_empty,
            pcm_count_o      => pcm_count,
            init_done_o      => audio_init_done,
            ac_mclk          => ac_mclk,
            ac_bclk          => ac_bclk,
            ac_pblrc         => ac_pblrc,
            ac_pbdat         => ac_pbdat,
            ac_muten         => ac_muten,
            ac_scl           => ac_scl,
            ac_sda           => ac_sda
        );

    -- MEM/WB Pipeline Register
    process(cpu_clk)
    begin
        if rising_edge(cpu_clk) then
            if cpu_rst = '1' then
                mem_wb_exec_result <= (others => '0');
                mem_wb_read_data   <= (others => '0');
                mem_wb_rd          <= (others => '0');
                mem_wb_mem_to_reg  <= '0';
                mem_wb_reg_write   <= '0';
            elsif global_stall = '0' then
                mem_wb_exec_result <= ex_mem_exec_result;
                mem_wb_read_data   <= mem_read_data;
                mem_wb_rd          <= ex_mem_rd;
                mem_wb_mem_to_reg  <= ex_mem_mem_to_reg;
                mem_wb_reg_write   <= ex_mem_reg_write;
            end if;
        end if;
    end process;

    -- =========================================================================
    -- STAGE 5: WB (Writeback)
    -- =========================================================================
    u_mux_mem_to_reg: entity work.Mux2
        port map(
            in_0    => mem_wb_exec_result,
            in_1    => mem_wb_read_data,
            sel     => mem_wb_mem_to_reg,
            mux_out => wb_write_data
        );

    wb_reg_write_eff <= mem_wb_reg_write and (not global_stall);

    process(cpu_clk)
    begin
        if rising_edge(cpu_clk) then
            heartbeat_cnt <= heartbeat_cnt + 1;
        end if;
    end process;

    led(0) <= pll_locked;
    led(1) <= heartbeat_cnt(24);
    led(2) <= vram_we;
    led(3) <= btn_sync(0) or btn_sync(1) or btn_sync(2);

end architecture Structural;

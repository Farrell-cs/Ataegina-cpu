library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

-- Simulation-only Framebuffer_RAM for --fast-rgb: replaces 524,288 resolved
-- std_logic signal elements with a flat shared variable integer array.
entity Framebuffer_RAM is
    generic(
        VRAM_WIDTH  : integer := 320;
        VRAM_HEIGHT : integer := 180;
        VRAM_SIZE   : integer := 57600
    );
    port(
        clk_cpu        : in  std_logic;
        cpu_we         : in  std_logic;
        cpu_addr       : in  std_logic_vector(15 downto 0);
        cpu_din        : in  std_logic_vector(7 downto 0);
        cpu_dout       : out std_logic_vector(7 downto 0);
        clk_hdmi       : in  std_logic;
        video_active_i : in  std_logic;
        hsync_i        : in  std_logic;
        vsync_i        : in  std_logic;
        pixel_x        : in  std_logic_vector(15 downto 0);
        pixel_y        : in  std_logic_vector(15 downto 0);
        video_active_o : out std_logic;
        hsync_o        : out std_logic;
        vsync_o        : out std_logic;
        rgb_out        : out std_logic_vector(23 downto 0)
    );
end entity Framebuffer_RAM;

architecture rtl of Framebuffer_RAM is

    type vram_array is array (0 to 65535) of integer range 0 to 255;
    shared variable ram : vram_array := (others => 0);

    signal read_addr_s1 : integer range 0 to 65535 := 0;
    signal active_s1    : std_logic := '0';
    signal hsync_s1     : std_logic := '0';
    signal vsync_s1     : std_logic := '0';

    signal bram_dout_s2 : integer range 0 to 255 := 0;
    signal active_s2    : std_logic := '0';
    signal hsync_s2     : std_logic := '0';
    signal vsync_s2     : std_logic := '0';

    signal pixel_reg_s3 : std_logic_vector(7 downto 0) := X"00";
    signal active_s3    : std_logic := '0';
    signal hsync_s3     : std_logic := '0';
    signal vsync_s3     : std_logic := '0';

begin

    process(clk_cpu)
        variable a_idx : integer range 0 to 65535;
    begin
        if rising_edge(clk_cpu) then
            a_idx := to_integer(unsigned(cpu_addr(15 downto 0)));
            cpu_dout <= std_logic_vector(to_unsigned(ram(a_idx), 8));
            if cpu_we = '1' then
                ram(a_idx) := to_integer(unsigned(cpu_din));
            end if;
        end if;
    end process;

    process(clk_hdmi)
        variable vx : integer range 0 to 511;
        variable vy : integer range 0 to 255;
    begin
        if rising_edge(clk_hdmi) then
            if video_active_i = '1' then
                vx := to_integer(unsigned(pixel_x(10 downto 2)));
                vy := to_integer(unsigned(pixel_y(9 downto 2)));
                read_addr_s1 <= vy * 320 + vx;
            else
                read_addr_s1 <= 0;
            end if;
            active_s1 <= video_active_i;
            hsync_s1  <= hsync_i;
            vsync_s1  <= vsync_i;

            if active_s1 = '1' then
                bram_dout_s2 <= ram(read_addr_s1);
            else
                bram_dout_s2 <= 0;
            end if;
            active_s2 <= active_s1;
            hsync_s2  <= hsync_s1;
            vsync_s2  <= vsync_s1;

            if active_s2 = '1' then
                pixel_reg_s3 <= std_logic_vector(to_unsigned(bram_dout_s2, 8));
            else
                pixel_reg_s3 <= X"00";
            end if;
            active_s3 <= active_s2;
            hsync_s3  <= hsync_s2;
            vsync_s3  <= vsync_s2;
        end if;
    end process;

    video_active_o <= active_s3;
    hsync_o        <= hsync_s3;
    vsync_o        <= vsync_s3;

    rgb_out(23 downto 16) <= pixel_reg_s3(7 downto 5) & pixel_reg_s3(7 downto 5) & pixel_reg_s3(7 downto 6) when active_s3 = '1' else X"00";
    rgb_out(15 downto 8)  <= pixel_reg_s3(4 downto 2) & pixel_reg_s3(4 downto 2) & pixel_reg_s3(4 downto 3) when active_s3 = '1' else X"00";
    rgb_out(7 downto 0)   <= pixel_reg_s3(1 downto 0) & pixel_reg_s3(1 downto 0) & pixel_reg_s3(1 downto 0) & pixel_reg_s3(1 downto 0) when active_s3 = '1' else X"00";

end architecture rtl;

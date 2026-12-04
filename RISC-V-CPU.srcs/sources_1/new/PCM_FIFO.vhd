library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use IEEE.NUMERIC_STD.ALL;

-- Synchronous single-clock 1024 x 32-bit Block RAM stereo PCM FIFO
-- Packed word layout: [31:16] = Right signed 16-bit, [15:0] = Left signed 16-bit.
-- Pops one stereo sample per rd_en pulse when non-empty; outputs silence (0) on underflow/flush.
entity PCM_FIFO is
    port(
        clk          : in  std_logic;
        rst          : in  std_logic;
        flush_i      : in  std_logic;
        wr_en        : in  std_logic;
        din          : in  std_logic_vector(31 downto 0);
        rd_en        : in  std_logic;
        dout         : out std_logic_vector(31 downto 0);
        full_o       : out std_logic;
        empty_o      : out std_logic;
        half_empty_o : out std_logic;
        count_o      : out unsigned(10 downto 0)
    );
end entity PCM_FIFO;

architecture Behavioral of PCM_FIFO is

    constant FIFO_DEPTH : integer := 1024;

    type ram_t is array (0 to FIFO_DEPTH - 1) of std_logic_vector(31 downto 0);
    signal ram : ram_t := (others => (others => '0'));

    attribute ram_style : string;
    attribute ram_style of ram : signal is "block";

    signal wr_ptr       : unsigned(9 downto 0) := (others => '0');
    signal rd_ptr       : unsigned(9 downto 0) := (others => '0');
    signal count_r      : unsigned(10 downto 0) := (others => '0');
    signal bram_dout    : std_logic_vector(31 downto 0) := (others => '0');
    signal dout_valid_r : std_logic := '0';

begin

    full_o       <= '1' when count_r = to_unsigned(FIFO_DEPTH, 11) else '0';
    empty_o      <= '1' when count_r = 0 else '0';
    half_empty_o <= '1' when count_r < to_unsigned(FIFO_DEPTH / 2, 11) else '0';
    count_o      <= count_r;
    dout         <= bram_dout when dout_valid_r = '1' else (others => '0');

    process(clk)
        variable do_write : boolean;
        variable do_read  : boolean;
    begin
        if rising_edge(clk) then
            if rst = '1' or flush_i = '1' then
                wr_ptr       <= (others => '0');
                rd_ptr       <= (others => '0');
                count_r      <= (others => '0');
                dout_valid_r <= '0';
            else
                do_write := (wr_en = '1') and (count_r < to_unsigned(FIFO_DEPTH, 11));
                do_read  := (rd_en = '1') and (count_r > 0);

                if do_write then
                    ram(to_integer(wr_ptr)) <= din;
                    wr_ptr                  <= wr_ptr + 1;
                end if;

                if do_read then
                    bram_dout    <= ram(to_integer(rd_ptr));
                    rd_ptr       <= rd_ptr + 1;
                    dout_valid_r <= '1';
                elsif rd_en = '1' then
                    -- Underflow: hold silence cleanly without advancing pointers
                    dout_valid_r <= '0';
                end if;

                if do_write and (not do_read) then
                    count_r <= count_r + 1;
                elsif (not do_write) and do_read then
                    count_r <= count_r - 1;
                end if;
            end if;
        end if;
    end process;

end architecture Behavioral;

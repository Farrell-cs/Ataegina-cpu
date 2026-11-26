library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use work.Constants.ALL;

entity Forwarding_Unit is
    port(
        id_ex_rs1        : in  std_logic_vector(REG_ADDR_WIDTH - 1 downto 0);
        id_ex_rs2        : in  std_logic_vector(REG_ADDR_WIDTH - 1 downto 0);
        ex_mem_reg_write : in  std_logic;
        ex_mem_rd        : in  std_logic_vector(REG_ADDR_WIDTH - 1 downto 0);
        mem_wb_reg_write : in  std_logic;
        mem_wb_rd        : in  std_logic_vector(REG_ADDR_WIDTH - 1 downto 0);
        forward_a        : out std_logic_vector(1 downto 0);
        forward_b        : out std_logic_vector(1 downto 0)
    );
end entity Forwarding_Unit;

architecture Behavioral of Forwarding_Unit is
begin

    -- "00" = ID/EX register value
    -- "10" = EX/MEM forwarded value (highest priority: most recent instruction)
    -- "01" = MEM/WB forwarded value
    process(id_ex_rs1, id_ex_rs2, ex_mem_reg_write, ex_mem_rd, mem_wb_reg_write, mem_wb_rd)
    begin
        if (ex_mem_reg_write = '1' and ex_mem_rd /= "00000" and ex_mem_rd = id_ex_rs1) then
            forward_a <= "10";
        elsif (mem_wb_reg_write = '1' and mem_wb_rd /= "00000" and mem_wb_rd = id_ex_rs1) then
            forward_a <= "01";
        else
            forward_a <= "00";
        end if;

        if (ex_mem_reg_write = '1' and ex_mem_rd /= "00000" and ex_mem_rd = id_ex_rs2) then
            forward_b <= "10";
        elsif (mem_wb_reg_write = '1' and mem_wb_rd /= "00000" and mem_wb_rd = id_ex_rs2) then
            forward_b <= "01";
        else
            forward_b <= "00";
        end if;
    end process;

end Behavioral;

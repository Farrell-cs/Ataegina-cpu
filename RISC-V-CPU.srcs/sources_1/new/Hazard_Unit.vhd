library IEEE;
use IEEE.STD_LOGIC_1164.ALL;
use work.Constants.ALL;

entity Hazard_Unit is
    port(
        id_ex_mem_read : in  std_logic;
        id_ex_rd       : in  std_logic_vector(REG_ADDR_WIDTH - 1 downto 0);
        if_id_rs1      : in  std_logic_vector(REG_ADDR_WIDTH - 1 downto 0);
        if_id_rs2      : in  std_logic_vector(REG_ADDR_WIDTH - 1 downto 0);
        load_use_stall : out std_logic
    );
end entity Hazard_Unit;

architecture Behavioral of Hazard_Unit is
begin

    load_use_stall <= '1' when (id_ex_mem_read = '1' and id_ex_rd /= "00000" and
                                (id_ex_rd = if_id_rs1 or id_ex_rd = if_id_rs2))
                      else '0';

end Behavioral;

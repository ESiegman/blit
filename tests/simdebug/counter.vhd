library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity counter is
  generic (W : natural := 8);
  port (clk, rst, en : in std_logic; q : out unsigned(W-1 downto 0));
end;

architecture rtl of counter is
  signal r : unsigned(W-1 downto 0) := (others => '0');
  function plus_one(a : unsigned) return unsigned is
    variable t : unsigned(a'range);
  begin
    t := a + 1;
    return t;
  end;
begin
  count : process (clk)
    variable seen : integer := 0;
  begin
    if rising_edge(clk) then
      if rst = '1' then
        r <= (others => '0');
      elsif en = '1' then
        seen := seen + 1;
        r <= plus_one(r);
      end if;
    end if;
  end process;
  q <= r;
end;

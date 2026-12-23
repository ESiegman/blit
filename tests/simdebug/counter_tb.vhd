library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity counter_tb is
end;

architecture sim of counter_tb is
  signal clk : std_logic := '0';
  signal rst : std_logic := '1';
  signal en : std_logic := '0';
  signal q : unsigned(7 downto 0);
  signal done : boolean := false;
begin
  clk <= not clk after 5 ns when not done;
  dut : entity work.counter port map (clk => clk, rst => rst, en => en, q => q);
  stim : process
  begin
    wait for 12 ns;
    rst <= '0';
    en <= '1';
    for i in 0 to 3 loop
      wait until rising_edge(clk);
      report "q=" & integer'image(to_integer(q));
    end loop;
    done <= true;
    wait;
  end process;
end;

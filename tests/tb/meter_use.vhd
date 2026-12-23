library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity meter_use is
end entity meter_use;

architecture sim of meter_use is
    signal clk     : std_logic := '0';
    signal rst     : std_logic := '1';
    signal take    : std_logic := '0';
    signal sample  : signed(9 downto 0) := (others => '0');
    signal highest : unsigned(9 downto 0);
    signal seen    : std_logic_vector(0 to 3);
    signal over    : std_logic;
    signal done    : boolean := false;
begin
    clk <= not clk after 5 ns when not done else '0';

    dut : entity work.meter
        generic map (BITS => 10, TWICE => true)
        port map (clk => clk, rst => rst, sample => sample, take => take, highest => highest, seen => seen, over => over);

    process
        variable x : integer := 3;
    begin
        for i in 0 to 59 loop
            wait until rising_edge(clk);
            x := (x * 37 + 11) mod 255;
            sample <= to_signed(x - 127, 10);
            if i mod 3 = 0 then
                take <= '0';
            else
                take <= '1';
            end if;
            if i < 2 or i = 40 then
                rst <= '1';
            else
                rst <= '0';
            end if;
        end loop;
        done <= true;
        wait;
    end process;
end architecture sim;

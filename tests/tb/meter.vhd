-- A level meter: VHDL's types on its ports, a generic, a package of its own.
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
use work.meter_pkg.all;

entity meter is
    generic (
        BITS  : positive := 8;
        TWICE : boolean  := false
    );
    port (
        clk     : in  std_logic;
        rst     : in  std_logic;
        sample  : in  signed(BITS - 1 downto 0);
        take    : in  std_logic;
        highest : out unsigned(BITS - 1 downto 0);
        seen    : out std_logic_vector(0 to 3);
        over    : out std_logic
    );
end entity meter;

architecture rtl of meter is
    signal top : unsigned(BITS - 1 downto 0);
    signal n   : unsigned(3 downto 0);
begin
    process (clk, rst)
        variable size : unsigned(BITS - 1 downto 0);
    begin
        if rst = '1' then
            top <= (others => '0');
            n   <= (others => '0');
        elsif rising_edge(clk) then
            if take = '1' then
                size := unsigned(abs(sample));
                if TWICE then
                    size := shift_left(size, 1);
                end if;
                if size > top then
                    top <= size;
                end if;
                n <= n + 1;
            end if;
        end if;
    end process;
    highest <= top;
    seen    <= std_logic_vector(n);
    over    <= '1' when top > LIMIT else '0';
end architecture rtl;

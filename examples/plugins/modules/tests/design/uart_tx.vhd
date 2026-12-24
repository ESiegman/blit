-- A UART's transmitter.
library ieee;
use ieee.std_logic_1164.all;

entity uart_tx is
  generic (
    CLOCK_HZ : positive := 50_000_000;
    BAUD     : positive := 115200
  );
  port (
    clk, rst : in  std_logic;
    data     : in  std_logic_vector(7 downto 0);
    valid    : in  std_logic := '0';
    ready    : out std_logic;
    tx       : out std_logic
  );
end entity uart_tx;

architecture rtl of uart_tx is
begin
  ready <= '1';
  tx    <= '1' when rst = '1' else data(0) and valid;
end architecture;

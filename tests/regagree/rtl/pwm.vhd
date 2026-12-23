-- The PWM channel of pwm.rdl behind Wishbone, in VHDL: offsets as
-- constants, the registers in processes of their own.
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;

entity pwm is
    port (
        clk_i  : in  std_ulogic;
        rstn_i : in  std_ulogic;
        cyc_i  : in  std_ulogic;
        stb_i  : in  std_ulogic;
        we_i   : in  std_ulogic;
        sel_i  : in  std_ulogic_vector(3 downto 0);
        adr_i  : in  std_ulogic_vector(31 downto 0);
        dat_i  : in  std_ulogic_vector(31 downto 0);
        dat_o  : out std_ulogic_vector(31 downto 0);
        ack_o  : out std_ulogic;
        pwm_o  : out std_ulogic;
        irq_o  : out std_ulogic
    );
end entity pwm;

architecture rtl of pwm is
    constant ctrl_offset_c    : std_ulogic_vector(5 downto 0) := "000000";
    constant period_offset_c  : std_ulogic_vector(5 downto 0) := "000100";
    constant duty_offset_c    : std_ulogic_vector(5 downto 0) := "001000";
    constant count_offset_c   : std_ulogic_vector(5 downto 0) := "001100";
    constant status_offset_c  : std_ulogic_vector(5 downto 0) := 6x"10";
    constant irq_set_offset_c : std_ulogic_vector(5 downto 0) := 6x"14";
    constant trigger_offset_c : std_ulogic_vector(5 downto 0) := 6x"18";
    constant periods_offset_c : std_ulogic_vector(5 downto 0) := 6x"1c";
    constant id_offset_c      : std_ulogic_vector(5 downto 0) := 6x"20";
    constant id_c             : std_ulogic_vector(31 downto 0) := x"50574d31";

    type ctrl_t is record
        en     : std_ulogic;
        invert : std_ulogic;
        div    : std_ulogic_vector(7 downto 0);
    end record;
    signal ctrl    : ctrl_t;
    signal period  : unsigned(15 downto 0);
    signal duty    : unsigned(15 downto 0);
    signal count   : unsigned(15 downto 0);
    signal status  : std_ulogic_vector(1 downto 0);
    signal irq_set : std_ulogic_vector(1 downto 0);
    signal trigger : std_ulogic_vector(7 downto 0);
    signal periods : unsigned(7 downto 0);

    signal prescale   : unsigned(7 downto 0);
    signal acc        : std_ulogic;
    signal wr, rd     : std_ulogic;
    signal tick, wrap : std_ulogic;
    signal offset     : std_ulogic_vector(5 downto 0);
begin
    acc    <= cyc_i and stb_i;
    wr     <= acc and we_i;
    rd     <= acc and not we_i;
    offset <= adr_i(5 downto 2) & "00";

    tick <= '1' when ctrl.en = '1' and std_ulogic_vector(prescale) = ctrl.div else '0';
    wrap <= '1' when tick = '1' and count >= period - 1 else '0';

    write_access : process (clk_i, rstn_i)
    begin
        if rstn_i = '0' then
            ctrl    <= (en => '0', invert => '0', div => x"10");
            period  <= to_unsigned(1000, 16);
            duty    <= to_unsigned(500, 16);
            irq_set <= (others => '0');
            trigger <= (others => '0');
        elsif rising_edge(clk_i) then
            if wr = '1' then
                if offset = ctrl_offset_c then
                    if sel_i(0) = '1' then
                        ctrl.en     <= dat_i(0);
                        ctrl.invert <= dat_i(1);
                    end if;
                    if sel_i(1) = '1' then
                        ctrl.div <= dat_i(15 downto 8);
                    end if;
                end if;
                if offset = period_offset_c then
                    period <= unsigned(dat_i(15 downto 0));
                end if;
                if offset = duty_offset_c then
                    duty <= unsigned(dat_i(period'range));
                end if;
                if offset = irq_set_offset_c then
                    irq_set <= irq_set or dat_i(1 downto 0);
                end if;
                if offset = trigger_offset_c then
                    trigger <= dat_i(7 downto 0);
                end if;
            end if;
        end if;
    end process write_access;

    counter : process (clk_i)
    begin
        if rising_edge(clk_i) then
            if rstn_i = '0' then
                prescale <= (others => '0');
                count    <= (others => '0');
                status   <= "00";
                periods  <= (others => '0');
            else
                if tick = '1' or ctrl.en = '0' then
                    prescale <= (others => '0');
                else
                    prescale <= prescale + 1;
                end if;
                if wrap = '1' or (wr = '1' and offset = trigger_offset_c) then
                    count <= (others => '0');
                elsif tick = '1' then
                    count <= count + 1;
                end if;
                for i in status'range loop
                    if wr = '1' and offset = status_offset_c and dat_i(i) = '1' then
                        status(i) <= '0';
                    end if;
                end loop;
                if wrap = '1' then
                    status(0) <= '1';
                end if;
                if tick = '1' and duty > period then
                    status(1) <= '1';
                end if;
                if rd = '1' and offset = periods_offset_c then
                    periods <= (0 => wrap, others => '0');
                elsif wrap = '1' and periods /= 255 then
                    periods <= periods + 1;
                end if;
            end if;
        end if;
    end process counter;

    read_access : process (clk_i)
    begin
        if rising_edge(clk_i) then
            ack_o <= acc;
            dat_o <= (others => '0');
            if rd = '1' then
                case offset is
                    when ctrl_offset_c =>
                        dat_o(0) <= ctrl.en;
                        dat_o(1) <= ctrl.invert;
                        dat_o(15 downto 8) <= ctrl.div;
                    when period_offset_c  => dat_o(15 downto 0) <= std_ulogic_vector(period);
                    when duty_offset_c    => dat_o(15 downto 0) <= std_ulogic_vector(duty);
                    when count_offset_c   => dat_o(15 downto 0) <= std_ulogic_vector(count);
                    when status_offset_c  => dat_o(1 downto 0) <= status;
                    when irq_set_offset_c => dat_o(1 downto 0) <= irq_set;
                    when periods_offset_c => dat_o(7 downto 0) <= std_ulogic_vector(periods);
                    when id_offset_c      => dat_o <= id_c;
                    when others           => null;
                end case;
            end if;
        end if;
    end process read_access;

    pwm_o <= ctrl.invert xor ctrl.en when count < duty else ctrl.invert;
    irq_o <= or (status and irq_set);
end architecture rtl;

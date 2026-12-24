// What blit's board scripts need inside Renode, compiled by Renode itself
// when a run starts (`include @blit_board.cs`), one object the monitor
// calls `blit`: the serial ports' bytes taken and given between two steps
// of the emulation, levels at pins, a device on an I2C bus that keeps
// silent or is unplugged, registers for a device that has no model, and
// bits that read as stuck.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Reflection;
using System.Text;

using Antmicro.Renode.Core;
using Antmicro.Renode.Core.Structure;
using Antmicro.Renode.Exceptions;
using Antmicro.Renode.Peripherals;
using Antmicro.Renode.Peripherals.Bus;
using Antmicro.Renode.Peripherals.GPIOPort;
using Antmicro.Renode.Peripherals.I2C;
using Antmicro.Renode.Peripherals.UART;

namespace Antmicro.Renode.Blit
{
    public static class BlitBoardExtensions
    {
        public static void CreateBlitBoard(this Emulation emulation, string name)
        {
            emulation.ExternalsManager.AddExternal(new BlitBoard(), name);
        }
    }

    public class BlitBoard : IExternal
    {
        // ---- serial ports

        public void Listen(IPeripheral port, int number)
        {
            if(!(port is IUART uart))
            {
                throw new RecoverableException("this is no serial port");
            }
            ports[number] = uart;
            uart.CharReceived += value =>
            {
                lock(said)
                {
                    said.Append(number.ToString(CultureInfo.InvariantCulture)).Append(':').Append(((byte)value).ToString("x2")).Append(' ');
                }
            };
        }

        // Everything printed since the last time: "0:41 0:54 1:0d ".
        public string Take()
        {
            lock(said)
            {
                var all = "<" + said + ">";
                said.Clear();
                return all;
            }
        }

        public void Put(int number, string hex)
        {
            foreach(var value in Bytes(hex))
            {
                ports[number].WriteChar(value);
            }
        }

        // ---- pins

        // A level at a port's pin. Some models take one only while the pin
        // is an output, though it is read as an input: where the level is
        // not there after, it is said again with the pin's bit set in the
        // register at `drive` (-1: there is none), which is then as it was.
        public void Level(IPeripheral port, int pin, bool high, int drive)
        {
            var receiver = (IGPIOReceiver)port;
            receiver.OnGPIO(pin, high);
            var levels = port is BaseGPIOPort
                ? (bool[])typeof(BaseGPIOPort).GetField("State", BindingFlags.Instance | BindingFlags.NonPublic | BindingFlags.Public)?.GetValue(port)
                : null;
            if(drive < 0 || levels == null || pin >= levels.Length || levels[pin] == high || !(port is IDoubleWordPeripheral registers))
            {
                return;
            }
            var before = registers.ReadDoubleWord(drive);
            registers.WriteDoubleWord(drive, before | 1u << pin);
            receiver.OnGPIO(pin, high);
            registers.WriteDoubleWord(drive, before);
        }

        // ---- devices on a bus

        public void Watch(IPeripheral device, string name)
        {
            devices[name] = device;
        }

        // The device at an address of an I2C bus, which can keep silent from
        // here on; `registers`: one that is nothing but registers in its place.
        public void Tap(IPeripheral bus, int address, string name, bool registers)
        {
            var container = bus as IPeripheralContainer<II2CPeripheral, NumberRegistrationPoint<int>>;
            var there = container == null ? null : container.Children.FirstOrDefault(x => x.RegistrationPoint.Address == address);
            if(there == null)
            {
                throw new RecoverableException("there is no device at this address");
            }
            devices[name] = there.Peripheral;
            if(registers)
            {
                var machine = bus.GetMachine();
                var own = new BlitRegisters();
                machine.UnregisterFromParent(there.Peripheral);
                container.Register(own, new NumberRegistrationPoint<int>(address));
                machine.SetLocalName(own, name);
                devices[name] = own;
            }
            if(!silences.TryGetValue(bus, out var silence))
            {
                silence = silences[bus] = Silenced(bus);
            }
            silence.Left[address] = 0;
            places[name] = (silence, address);
        }

        // The controllers look a device up as a transfer starts, in the
        // dictionary they have from Renode's own container; one that is not
        // found is a NACK. That dictionary is given a comparer that finds
        // nothing at an address nobody answers at.
        private static Silence Silenced(IPeripheral bus)
        {
            const BindingFlags all = BindingFlags.Instance | BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.DeclaredOnly;
            var holders = new List<object> { bus };
            for(var type = bus.GetType(); type != null; type = type.BaseType)
            {
                holders.AddRange(type.GetFields(all).Where(x => typeof(IPeripheralContainer<II2CPeripheral, NumberRegistrationPoint<int>>).IsAssignableFrom(x.FieldType)).Select(x => x.GetValue(bus)));
            }
            foreach(var holder in holders.Where(x => x != null))
            {
                for(var type = holder.GetType(); type != null; type = type.BaseType)
                {
                    var field = type.GetField("ChildCollection", all);
                    if(field != null && field.GetValue(holder) is Dictionary<int, II2CPeripheral> children)
                    {
                        var silence = new Silence();
                        field.SetValue(holder, new Dictionary<int, II2CPeripheral>(children, silence));
                        return silence;
                    }
                }
            }
            throw new RecoverableException("this bus cannot lose a device: " + bus.GetType().Name);
        }

        public void Channel(string name, string channel, string value)
        {
            var device = devices[name];
            var property = device.GetType().GetProperty(channel);
            var kinds = new [] { typeof(decimal), typeof(double), typeof(float), typeof(int), typeof(uint), typeof(short), typeof(ushort), typeof(byte), typeof(long), typeof(ulong) };
            if(property == null || !property.CanWrite || !kinds.Contains(property.PropertyType))
            {
                var all = device.GetType().GetProperties().Where(x => x.CanWrite && x.GetSetMethod() != null && kinds.Contains(x.PropertyType)).Select(x => x.Name).OrderBy(x => x);
                throw new RecoverableException(name + " has no channel " + channel + ": " + string.Join(", ", all));
            }
            var number = decimal.Parse(value, NumberStyles.Float, CultureInfo.InvariantCulture);
            property.SetValue(device, Convert.ChangeType(number, property.PropertyType, CultureInfo.InvariantCulture));
        }

        public void Registers(string name, int at, string hex)
        {
            foreach(var value in Bytes(hex))
            {
                ((BlitRegisters)devices[name]).Held[(byte)at++] = value;
            }
        }

        // The next times it is spoken to, it does not answer.
        public void Drop(string name, int replies)
        {
            var (silence, address) = places[name];
            silence.Left[address] += replies;
        }

        public void Plug(string name, bool plugged)
        {
            var (silence, address) = places[name];
            if(plugged)
            {
                silence.Gone.Remove(address);
            }
            else
            {
                silence.Gone.Add(address);
            }
        }

        // ---- bits and memory

        public void Stick(IPeripheral on, ulong address, int bit, bool high)
        {
            var bus = (SystemBus)on;
            var found = bus.WhatIsAt(address);
            if(found == null)
            {
                throw new RecoverableException("there is nothing at 0x" + address.ToString("x"));
            }
            var stuck = new Bit { Offset = (long)(address - found.RegistrationPoint.Range.StartAddress + found.RegistrationPoint.Offset), Mask = (byte)(1 << bit), High = high };
            if(!bits.TryGetValue(found.Peripheral, out var held))
            {
                held = bits[found.Peripheral] = new List<Bit>();
            }
            held.RemoveAll(x => x.Offset == stuck.Offset && x.Mask == stuck.Mask);
            held.Add(stuck);
            // (The processor reads memory by itself, unless told to ask the bus.)
            if(found.Peripheral is IMemory && asked.Add(address))
            {
                bus.SetPageAccessViaIo(address);
                // (It forgets that when it is reset.)
                bus.Machine.MachineReset += _ => bus.SetPageAccessViaIo(address);
            }
            Hook(bus, found.Peripheral);
        }

        public void Free(IPeripheral on, ulong address, int bit)
        {
            var found = ((SystemBus)on).WhatIsAt(address);
            if(found == null || !bits.TryGetValue(found.Peripheral, out var held))
            {
                return;
            }
            var offset = (long)(address - found.RegistrationPoint.Range.StartAddress + found.RegistrationPoint.Offset);
            held.RemoveAll(x => x.Offset == offset && x.Mask == (byte)(1 << bit));
        }

        // What a memory holds once its supply has gone: nothing one could count on.
        public void Scribble(IPeripheral on, ulong address, ulong size)
        {
            var random = new Random(0x626c6974);
            var bytes = new byte[size];
            random.NextBytes(bytes);
            ((SystemBus)on).WriteBytes(bytes, address);
        }

        private void Hook(SystemBus bus, IBusPeripheral peripheral)
        {
            var held = bits[peripheral];
            bus.SetHookAfterPeripheralRead<byte>(peripheral, (value, offset) => (byte)Held(held, value, offset, 1));
            bus.SetHookAfterPeripheralRead<ushort>(peripheral, (value, offset) => (ushort)Held(held, value, offset, 2));
            bus.SetHookAfterPeripheralRead<uint>(peripheral, (value, offset) => (uint)Held(held, value, offset, 4));
            bus.SetHookAfterPeripheralRead<ulong>(peripheral, (value, offset) => Held(held, value, offset, 8));
        }

        private static ulong Held(List<Bit> held, ulong value, long offset, int width)
        {
            foreach(var bit in held)
            {
                if(bit.Offset < offset || bit.Offset >= offset + width)
                {
                    continue;
                }
                var mask = (ulong)bit.Mask << (int)(8 * (bit.Offset - offset));
                value = bit.High ? value | mask : value & ~mask;
            }
            return value;
        }

        private static byte[] Bytes(string hex)
        {
            return Enumerable.Range(0, hex.Length / 2).Select(x => byte.Parse(hex.Substring(2 * x, 2), NumberStyles.HexNumber, CultureInfo.InvariantCulture)).ToArray();
        }

        private readonly StringBuilder said = new StringBuilder();
        private readonly Dictionary<int, IUART> ports = new Dictionary<int, IUART>();
        private readonly Dictionary<string, IPeripheral> devices = new Dictionary<string, IPeripheral>();
        private readonly HashSet<ulong> asked = new HashSet<ulong>();
        private readonly Dictionary<IPeripheral, List<Bit>> bits = new Dictionary<IPeripheral, List<Bit>>();
        private readonly Dictionary<IPeripheral, Silence> silences = new Dictionary<IPeripheral, Silence>();
        private readonly Dictionary<string, (Silence, int)> places = new Dictionary<string, (Silence, int)>();

        // Compares addresses, but for those nobody answers at just now.
        private class Silence : IEqualityComparer<int>
        {
            public int GetHashCode(int address)
            {
                refused = Gone.Contains(address);
                if(!refused && Left.TryGetValue(address, out var left) && left > 0)
                {
                    Left[address] = left - 1;
                    refused = true;
                }
                return address;
            }

            public bool Equals(int one, int other)
            {
                return !refused && one == other;
            }

            public Dictionary<int, int> Left { get; } = new Dictionary<int, int>();

            public HashSet<int> Gone { get; } = new HashSet<int>();

            private bool refused;
        }

        private class Bit
        {
            public long Offset;
            public byte Mask;
            public bool High;
        }
    }

    // A device on an I2C bus that is nothing but the registers a script says.
    public class BlitRegisters : II2CPeripheral
    {
        public void Reset()
        {
            at = 0;
            started = false;
        }

        // The first byte says which register, as most devices have it.
        public void Write(byte[] data)
        {
            foreach(var value in data)
            {
                if(started)
                {
                    Held[at++] = value;
                    continue;
                }
                started = true;
                at = value;
                // (Some take the highest bit as "and the next ones".)
                if(!Held.ContainsKey(at) && Held.ContainsKey((byte)(at & 0x7f)))
                {
                    at &= 0x7f;
                }
            }
        }

        public byte[] Read(int count = 1)
        {
            started = false;
            var reply = new byte[count];
            for(var i = 0; i < count; ++i, ++at)
            {
                Held.TryGetValue(at, out reply[i]);
            }
            return reply;
        }

        public void FinishTransmission()
        {
            started = false;
        }

        public Dictionary<byte, byte> Held { get; } = new Dictionary<byte, byte>();

        private bool started;
        private byte at;
    }
}

using System;
using Antmicro.Renode.Core;
using Antmicro.Renode.Peripherals.Bus;
using Antmicro.Renode.Time;

namespace Antmicro.Renode.Peripherals.Timers
{
    // Count at the frequency supplied by the device tree, in guest virtual time.
    public sealed class Mg186Counter : IDoubleWordPeripheral, IKnownSize
    {
        public Mg186Counter(IMachine machine, ulong frequency)
        {
            this.bus = machine.GetSystemBus(this);
            this.clock = new LimitTimer(machine.ClockSource, frequency, this, "AC", ulong.MaxValue,
                direction: Direction.Ascending, enabled: true);
        }

        public ulong Ticks
        {
            get
            {
                if(bus.TryGetCurrentCPU(out var cpu))
                {
                    cpu.SyncTime();
                }
                return clock.Value;
            }
        }

        public uint ReadDoubleWord(long offset)
        {
            switch(offset)
            {
                case 0: return (uint)Ticks;
                case 4: return (uint)(Ticks >> 32);
                default: return 0;
            }
        }

        public void WriteDoubleWord(long offset, uint value) { }
        public void Reset() { clock.Reset(); }
        public long Size => 8;
        private readonly IBusController bus;
        private readonly LimitTimer clock;
    }

    // Timer 0 subset used by the diagnostic kernel's mt53xx clock-event driver.
    public sealed class Mg186Timer : IDoubleWordPeripheral, IKnownSize
    {
        public Mg186Timer(IMachine machine, Mg186Counter counter, ulong frequency)
        {
            this.counter = counter;
            IRQ = new GPIO();
            alarm = new LimitTimer(machine.ClockSource, frequency, this, "timer0", uint.MaxValue,
                direction: Direction.Descending, workMode: WorkMode.OneShot, eventEnabled: true);
            alarm.LimitReached += Expire;
        }

        public void Reset()
        {
            alarm.Reset();
            IRQ.Unset();
            control = compare = interval = interruptMask = 0;
            CompareWrites = Expirations = ControlWrites = Cleared = 0;
            hasCompare = false;
        }

        public uint ReadDoubleWord(long offset)
        {
            switch(offset)
            {
                case 0x60: return compare;
                case 0x64: return (uint)counter.Ticks;
                case 0x78: return control;
                case 0x84: return interruptMask;
                case 0x184: return (uint)(counter.Ticks >> 32);
                default: return 0;
            }
        }

        public void WriteDoubleWord(long offset, uint value)
        {
            switch(offset)
            {
                case 0x60:
                    CompareWrites++;
                    hasCompare = true;
                    compare = value;
                    interval = unchecked(compare - (uint)counter.Ticks);
                    if((control & 1) != 0) Schedule();
                    break;
                case 0x78:
                    ControlWrites++;
                    control = value;
                    if((value & 1) == 0) alarm.Enabled = false;
                    else if(hasCompare) Schedule();
                    break;
                case 0x84:
                    interruptMask = value;
                    break;
                case 0x88:
                    if((value & (1u << 11)) != 0) ClearLine();
                    break;
                case 0x1b8:
                    if((value & 1) != 0) ClearLine();
                    break;
            }
        }

        private void ClearLine()
        {
            if(IRQ.IsSet) Cleared++;
            IRQ.Unset();
        }

        private void Schedule()
        {
            uint remaining = unchecked(compare - (uint)counter.Ticks);
            alarm.Enabled = false;
            alarm.Limit = Math.Max(1u, remaining);
            alarm.ResetValue();
            alarm.Enabled = true;
        }

        private void Expire()
        {
            Expirations++;
            IRQ.Set();
            if((control & 3) == 3 && interval != 0)
            {
                compare += interval;
                alarm.Limit = interval;
                alarm.ResetValue();
                alarm.Enabled = true;
            }
        }

        public long Size => 0x1000;
        public GPIO IRQ { get; }
        public uint CompareWrites { get; private set; }
        public uint ControlWrites { get; private set; }
        public uint Expirations { get; private set; }
        public uint Cleared { get; private set; }
        private uint control, compare, interval, interruptMask;
        private bool hasCompare;
        private readonly Mg186Counter counter;
        private readonly LimitTimer alarm;
    }
}

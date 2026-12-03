using System.Text;
using Antmicro.Renode.Peripherals.Bus;
using Antmicro.Renode.Core;

namespace Antmicro.Renode.Peripherals.UART
{
    // Transmit-only console. Characters leave the guest FIFO immediately.
    public sealed class Mg186Serial : IDoubleWordPeripheral, IBytePeripheral, IKnownSize
    {
        public Mg186Serial(bool auxiliaryBank = false)
        {
            this.auxiliaryBank = auxiliaryBank;
        }

        public uint ReadDoubleWord(long offset)
        {
            if(auxiliaryBank)
            {
                switch(offset)
                {
                    case 0x34: case 0x74: case 0xb4: return 0x1f00;
                    default: return 0;
                }
            }
            switch(offset)
            {
                case 0: return 0;
                case 4: return 0x42; // No RX data, transparent mode, TX ready.
                case 0x4c: case 0xcc: return 0x1f00; // 31 transmit slots available.
                default: return 0;
            }
        }

        public void WriteDoubleWord(long offset, uint value)
        {
            if(!auxiliaryBank && offset == 0 && text.Length < 262144)
            {
                text.Append((char)(value & 0xff));
            }
        }

        public byte ReadByte(long offset) => (byte)(ReadDoubleWord(offset & ~3L) >> (8 * (int)(offset & 3)));
        public void WriteByte(long offset, byte value) => WriteDoubleWord(offset, value);
        public long Size => auxiliaryBank ? 0xc0 : 0x1000;
        public string Output => text.ToString();
        public void Reset() { text.Clear(); }
        private readonly bool auxiliaryBank;
        private readonly StringBuilder text = new StringBuilder();
    }
}

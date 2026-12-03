using System.Collections.Generic;
using Antmicro.Renode.Core;
using Antmicro.Renode.Peripherals.Bus;

namespace Antmicro.Renode.Peripherals.Network
{
    // Boot-time STAR management interface with a disconnected internal PHY.
    // Register layout: drivers/net/ethernet/star/{star_mac.h,starmac.c,star_phy.c}.
    public sealed class Mg186Star : IDoubleWordPeripheral, IKnownSize
    {
        public Mg186Star()
        {
            Reset();
        }

        public uint ReadDoubleWord(long offset)
        {
            switch(offset)
            {
                case 0x00: return mdio;
                case 0x04: return phyControl;
                case 0x08: return macConfig;
                // A locally administered address reserved for this emulated machine.
                case 0x14: return 0x0200;
                case 0x18: return 0x00000186;
                default: return 0;
            }
        }

        public void WriteDoubleWord(long offset, uint value)
        {
            switch(offset)
            {
                case 0x00:
                    ExecuteMdio(value);
                    break;
                case 0x04:
                    phyControl = value & ~0x7fu; // Low seven bits report link status.
                    break;
                case 0x08:
                    uint ready = macConfig & PowerDownReady;
                    if((value & PowerDown) != 0 && (macConfig & PowerDown) == 0)
                    {
                        ready = PowerDownReady;
                    }
                    if((value & PowerDownReady) != 0 || (value & PowerDown) == 0)
                    {
                        ready = 0;
                    }
                    macConfig = (value & ~PowerDownReady) | ready;
                    break;
            }
        }

        private void ExecuteMdio(uint value)
        {
            if((value & Done) != 0)
            {
                mdio &= ~Done;
            }
            uint command = value & (ReadCommand | WriteCommand);
            if((value & (1u << 5)) != 0 || (command != ReadCommand && command != WriteCommand))
            {
                return; // Only Clause 22 is implemented.
            }
            int address = (int)(value & 31);
            int register = (int)((value >> 8) & 31);
            ushort data = (ushort)(value >> 16);
            if(command == ReadCommand)
            {
                MdioReads++;
                data = address == 0 ? ReadPhy(register) : (ushort)0xffff;
            }
            else
            {
                MdioWrites++;
                if(address == 0)
                {
                    WritePhy(register, data);
                }
            }
            mdio = ((uint)data << 16) | Done | (value & 0x1f1f);
        }

        private ushort ReadPhy(int register)
        {
            if(register == 31)
            {
                return page;
            }
            ushort value;
            values.TryGetValue((page << 5) | register, out value);
            return value;
        }

        private void WritePhy(int register, ushort data)
        {
            if(register == 31)
            {
                page = data;
                return;
            }
            if(page == 0)
            {
                if(register == 0 && (data & 0x8000) != 0)
                {
                    ResetPhy();
                    return;
                }
                if(register == 1 || register == 2 || register == 3 || register == 5)
                {
                    return; // Status, identifier and link partner are read-only on page zero.
                }
                if(register == 0)
                {
                    data = (ushort)(data & ~0x0200); // Restart autonegotiation self-clears.
                }
            }
            values[(page << 5) | register] = data;
        }

        private void ResetPhy()
        {
            page = 0;
            values.Clear();
            values[0] = 0x1000; // Autonegotiation enabled.
            values[1] = 0x7809; // 10/100, autonegotiation capable, link down.
            values[3] = 0x0430; // PHYID2_INTVITESSE in the matching driver.
            values[4] = 0x01e1; // Advertise 10/100. No link partner is attached.
        }

        public void Reset()
        {
            mdio = phyControl = macConfig = 0;
            MdioReads = MdioWrites = 0;
            ResetPhy();
        }

        public long Size => 0x140;
        public int MdioReads { get; private set; }
        public int MdioWrites { get; private set; }
        private ushort page;
        private uint mdio, phyControl, macConfig;
        private readonly Dictionary<int, ushort> values = new Dictionary<int, ushort>();
        private const uint ReadCommand = 1u << 14, WriteCommand = 1u << 13, Done = 1u << 15;
        private const uint PowerDown = 1u << 31, PowerDownReady = 1u << 29;
    }
}

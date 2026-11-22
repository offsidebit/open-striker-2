// Hardware register addresses of the Dreamcast (Holly system bus, PowerVR2,
// AICA) and of the SH-4's on-chip peripherals, with their official names.
// Addresses are physical (area 0 / P4), as the memory map in mem.cpp decodes
// them.
#pragma once
#include <cstdint>

namespace vs2::reg {

// --- Holly system bus (SB_*) ---------------------------------------------------------------------------------------
constexpr uint32_t kSystemBusBegin = 0x005F6800;
constexpr uint32_t kSystemBusEnd = 0x005F8000;    // exclusive
// channel-2 DMA (SH-4 DMAC channel 2 -> TA / texture memory)
constexpr uint32_t kSbC2dDestination = 0x005F6800;   // SB_C2DSTAT
constexpr uint32_t kSbC2dLength = 0x005F6804;        // SB_C2DLEN
constexpr uint32_t kSbC2dStart = 0x005F6808;         // SB_C2DST
constexpr uint32_t kSbSortDmaStart = 0x005F6820;     // SB_SDST
constexpr uint32_t kSbLmmode0 = 0x005F6884;          // SB_LMMODE0: texture bus width, channel 0
constexpr uint32_t kSbLmmode1 = 0x005F6888;          // SB_LMMODE1: channel 1
constexpr uint32_t kSbFifoStatus = 0x005F688C;       // SB_FFST
constexpr uint32_t kSbRevision = 0x005F689C;         // SB_SBREV
// interrupt status and masks (normal / external / error), per SH-4 level 2, 4, 6
constexpr uint32_t kSbIstNrm = 0x005F6900;           // SB_ISTNRM
constexpr uint32_t kSbIstExt = 0x005F6904;           // SB_ISTEXT
constexpr uint32_t kSbIstErr = 0x005F6908;           // SB_ISTERR
constexpr uint32_t kSbIml2Nrm = 0x005F6910;          // SB_IML2NRM
constexpr uint32_t kSbIml2Ext = 0x005F6914;          // SB_IML2EXT
constexpr uint32_t kSbIml2Err = 0x005F6918;          // SB_IML2ERR
constexpr uint32_t kSbIml4Nrm = 0x005F6920;          // SB_IML4NRM
constexpr uint32_t kSbIml4Ext = 0x005F6924;          // SB_IML4EXT
constexpr uint32_t kSbIml4Err = 0x005F6928;          // SB_IML4ERR
constexpr uint32_t kSbIml6Nrm = 0x005F6930;          // SB_IML6NRM
constexpr uint32_t kSbIml6Ext = 0x005F6934;          // SB_IML6EXT
constexpr uint32_t kSbIml6Err = 0x005F6938;          // SB_IML6ERR
// maple (controller bus) DMA
constexpr uint32_t kSbMapleDmaAddress = 0x005F6C04;  // SB_MDSTAR: command table address
constexpr uint32_t kSbMapleDmaStart = 0x005F6C18;    // SB_MDST
// GD-ROM drive (ATA task-file registers)
constexpr uint32_t kGdromBegin = 0x005F7000;
constexpr uint32_t kGdromEnd = 0x005F7100;           // exclusive
constexpr uint32_t kGdromAltStatus = 0x005F7018;     // alternate status / device control
constexpr uint32_t kGdromStatus = 0x005F709C;        // status / command
// G2 bus DMA (AICA and expansion), four channels 0x20 apart
constexpr uint32_t kSbG2DmaBase = 0x005F7800;        // SB_ADSTAG (channel 0's first register)
constexpr uint32_t kSbG2DmaStride = 0x20;
constexpr uint32_t kSbG2DmaStart0 = 0x005F7818;      // SB_ADST
constexpr uint32_t kSbG2DmaStart1 = 0x005F7838;      // SB_E1ST
constexpr uint32_t kSbG2DmaStart2 = 0x005F7858;      // SB_E2ST
constexpr uint32_t kSbG2DmaStart3 = 0x005F7878;      // SB_DDST
// PVR DMA (system memory <-> texture memory)
constexpr uint32_t kSbPvrDmaPvrAddress = 0x005F7C00; // SB_PDSTAP
constexpr uint32_t kSbPvrDmaSysAddress = 0x005F7C04; // SB_PDSTAR
constexpr uint32_t kSbPvrDmaLength = 0x005F7C08;     // SB_PDLEN
constexpr uint32_t kSbPvrDmaDirection = 0x005F7C0C;  // SB_PDDIR
constexpr uint32_t kSbPvrDmaStart = 0x005F7C18;      // SB_PDST

// --- PowerVR2 core ---------------------------------------------------------------------------------------------------
constexpr uint32_t kPvrBegin = 0x005F8000;
constexpr uint32_t kPvrEnd = 0x005FA000;  // exclusive
constexpr uint32_t kPvrId = 0x005F8000;  // ID
constexpr uint32_t kPvrRevision = 0x005F8004;  // REVISION
constexpr uint32_t kPvrSoftReset = 0x005F8008;  // SOFTRESET
constexpr uint32_t kPvrStartRender = 0x005F8014;  // STARTRENDER
constexpr uint32_t kPvrParamBase = 0x005F8020;  // PARAM_BASE
constexpr uint32_t kPvrShadowScale = 0x005F8074;  // SHADOW_SCALE
constexpr uint32_t kPvrIspBackground = 0x005F808C;  // ISP_BACKGND_T
constexpr uint32_t kPvrIspFeedConfig = 0x005F8098;  // ISP_FEED_CFG
constexpr uint32_t kPvrFogColorRam = 0x005F80B0;  // FOG_COL_RAM
constexpr uint32_t kPvrFogColorVertex = 0x005F80B4;  // FOG_COL_VERT
constexpr uint32_t kPvrFogDensity = 0x005F80B8;  // FOG_DENSITY
constexpr uint32_t kPvrSpgVblankInt = 0x005F80CC;  // SPG_VBLANK_INT
constexpr uint32_t kPvrSpgLoad = 0x005F80D8;  // SPG_LOAD
constexpr uint32_t kPvrPaletteControl = 0x005F8108;  // PAL_RAM_CTRL
constexpr uint32_t kPvrSpgStatus = 0x005F810C;  // SPG_STATUS
constexpr uint32_t kPvrPunchThroughRef = 0x005F811C;  // PT_ALPHA_REF
constexpr uint32_t kPvrTaObjectListBase = 0x005F8124;  // TA_OL_BASE
constexpr uint32_t kPvrTaIspBase = 0x005F8128;  // TA_ISP_BASE
constexpr uint32_t kPvrTaNextOpb = 0x005F8134;  // TA_NEXT_OPB
constexpr uint32_t kPvrTaItpCurrent = 0x005F8138;  // TA_ITP_CURRENT
constexpr uint32_t kPvrTaListInit = 0x005F8144;  // TA_LIST_INIT
constexpr uint32_t kPvrTaListContinue = 0x005F8160;  // TA_LIST_CONT
constexpr uint32_t kPvrTaNextOpbInit = 0x005F8164;  // TA_NEXT_OPB_INIT
constexpr uint32_t kPvrFogTable = 0x005F8200;  // FOG_TABLE (128 entries)
constexpr uint32_t kPvrPaletteRam = 0x005F9000;  // PALETTE_RAM (1024 entries)

// --- AICA (sound) ----------------------------------------------------------------------------------------------------
constexpr uint32_t kAicaRegisters = 0x00700000;
constexpr uint32_t kAicaRtc = 0x00710000;  // real-time clock: seconds since 1950 (two 16-bit halves)
constexpr uint32_t kAicaRtcEnd = 0x00710008;  // exclusive
constexpr uint32_t kAicaEnd = 0x00720000;  // end of the register area (exclusive)

// --- SH-4 on-chip peripherals (P4 area) ------------------------------------------------------------------------------
constexpr uint32_t kSh4P4Begin = 0xFF000000;
constexpr uint32_t kSh4Tra = 0xFF000020;  // TRA: TRAPA immediate
constexpr uint32_t kSh4Expevt = 0xFF000024;  // EXPEVT: exception event code
constexpr uint32_t kSh4Intevt = 0xFF000028;  // INTEVT: interrupt event code
constexpr uint32_t kSh4ProcessorVersion = 0xFF000030;  // PVR: processor version
constexpr uint32_t kSh4Qacr0 = 0xFF000038;  // QACR0: store queue 0 area
constexpr uint32_t kSh4Qacr1 = 0xFF00003C;  // QACR1: store queue 1 area
constexpr uint32_t kSh4Rfcr = 0xFF800028;  // RFCR: refresh count (the BIOS polls it)
constexpr uint32_t kSh4Pctra = 0xFF80002C;  // PCTRA: port control
constexpr uint32_t kSh4Pdtra = 0xFF800030;  // PDTRA: port data (cable type)
constexpr uint32_t kSh4Sdmr = 0xFF900000;  // SDMR: SDRAM mode register area
constexpr uint32_t kSh4DmacBase = 0xFFA00000;  // DMAC channel registers
constexpr uint32_t kSh4Dmaor = 0xFFA00040;  // DMAOR
constexpr uint32_t kSh4Icr = 0xFFD00000;  // ICR: interrupt control
constexpr uint32_t kSh4Ipra = 0xFFD00004;  // IPRA: interrupt priorities A
constexpr uint32_t kSh4Iprb = 0xFFD00008;  // IPRB
constexpr uint32_t kSh4Iprc = 0xFFD0000C;  // IPRC
constexpr uint32_t kSh4Tocr = 0xFFD80000;  // TOCR: timer output control
constexpr uint32_t kSh4Tstr = 0xFFD80004;  // TSTR: timer start
constexpr uint32_t kSh4TimerChannels = 0xFFD80008;  // TCOR0/TCNT0/TCR0, then channels 1 and 2 (12 bytes each)
constexpr uint32_t kSh4TimerChannelsEnd = 0xFFD8002C;  // exclusive
constexpr uint32_t kSh4Scftdr2 = 0xFFE8000C;  // SCIF transmit data
constexpr uint32_t kSh4Scfsr2 = 0xFFE80010;  // SCIF status
constexpr uint32_t kSh4Scfdr2 = 0xFFE8001C;  // SCIF FIFO data count

}  // namespace vs2::reg

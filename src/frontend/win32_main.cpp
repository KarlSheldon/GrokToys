// Windows 11 frontend. The emulation core is platform-independent; this file is
// the only piece that talks to Win32, GDI and WASAPI.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <mmreg.h>
#include <xinput.h>
#pragma comment(lib, "xinput.lib")

#pragma comment(lib, "ole32.lib")

#include "a500/disk_file.hpp"
#include "a500/disk_image.hpp"
#include "a500/ffs_volume.hpp"
#include "a500/aaa_disk_patch.hpp"
#include "a500/aaa_patch.hpp"
#include "a500/hdz_image.hpp"
#include "a500/rom_file.hpp"
#include "a500/machine.hpp"
#include "a500/chipset.hpp"
#include "a500/print_spool.hpp"
#include "a500/video_out.hpp"
#include "video_d3d11.hpp"
#include "software_search.hpp"
#include "bookshelf_window.hpp"
#include "model_carousel.hpp"
#include "expansion_window.hpp"
#include "startup_splash.hpp"
#include "asm_ide_window.hpp"

#include <shlobj.h>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")

#pragma comment(lib, "comctl32.lib")

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

namespace {
constexpr int kIdLoadRom = 1001;
constexpr int kIdLoadExt = 1002;
constexpr int kIdInsert0 = 1003;
constexpr int kIdEject0 = 1004;
constexpr int kIdInsert1 = 1005;
constexpr int kIdEject1 = 1006;
constexpr int kIdLoadHdf = 1007;
constexpr int kIdLoadBoot = 1008;
constexpr int kIdExit = 1009;
constexpr int kIdReset = 1010;
constexpr int kIdPause = 1011;
constexpr int kIdSlow = 1012;
constexpr int kIdRebootFromDf0 = 1013;
constexpr int kIdRestoreAllAndReset = 1014;
constexpr int kIdModelA1000Boot = 1030;
constexpr int kIdModelA1000 = 1031;
constexpr int kIdModelA500_12 = 1032;
constexpr int kIdModelA500 = 1033;
constexpr int kIdModelA500HD8 = 1034;
constexpr int kIdModelA500A530 = 1035;
constexpr int kIdModelA500Plus = 1036;
constexpr int kIdModelA600 = 1037;
constexpr int kIdModelA600HD = 1038;
constexpr int kIdModelCDTV = 1039;
constexpr int kIdModelA3000 = 1050;
constexpr int kIdModelA3000T = 1051;
constexpr int kIdModelA3000T40 = 1052;
constexpr int kIdModelA3000UX = 1053;
constexpr int kIdModelA3500 = 1054;
constexpr int kIdModelA1500 = 1055;
constexpr int kIdModelA2000HD = 1056;
constexpr int kIdModelA2500A_20 = 1057;
constexpr int kIdModelA2500A_30 = 1058;
constexpr int kIdModelA2500B_20 = 1059;
constexpr int kIdModelA2500B_30 = 1060;
constexpr int kIdModelA2500UX = 1061;
constexpr int kIdModelA3000_31 = 1062;
constexpr int kIdModelA1200_30 = 1063;
constexpr int kIdModelA1200 = 1064;
constexpr int kIdModelA1200HD = 1065;
constexpr int kIdModelCD32 = 1066;
constexpr int kIdModelA4000_030 = 1067;
constexpr int kIdModelA4000_040 = 1068;
constexpr int kIdModelA4000T = 1069;
constexpr int kIdModelWalker = 1070;
constexpr int kIdModelA1200HDPiStorm = 1071;
constexpr int kIdModelA1200HDVampire = 1072;
constexpr int kIdModelPegasos2G3 = 1073;
constexpr int kIdModelPegasos2G4 = 1074;
constexpr int kIdModelSam460ex = 1075;
constexpr int kIdModelSam460cr = 1076;
constexpr int kIdRam0 = 1020;
constexpr int kIdRam2 = 1021;
constexpr int kIdRam4 = 1022;
constexpr int kIdRam8 = 1023;
constexpr int kIdVidRgb = 1100;
constexpr int kIdVidComp = 1101;
constexpr int kIdVidRf = 1102;
constexpr int kIdVidEffects = 1103;
constexpr int kIdBezel1084 = 1104;
constexpr int kIdVidPal = 1105;
constexpr int kIdVidNtsc = 1106;
constexpr int kIdVidInputToggle = 1107;
constexpr int kIdVidInputAuto = 1108;
constexpr int kIdVidInputAmiga = 1109;
constexpr int kIdVidInputRtg = 1110;
constexpr int kIdVidInputRpi = 1111;
constexpr int kIdRpiAttachSd = 1112;
constexpr int kIdRpiEjectSd = 1113;
constexpr int kIdRpiReboot = 1114;
constexpr int kIdVidInputPcBridge = 1115;
constexpr int kSlider0 = 3000;
constexpr int kPresetClean = 3100;
constexpr int kPreset1084 = 3101;
constexpr int kPresetComp = 3102;
constexpr int kPresetRf = 3103;
constexpr int kPresetReset = 3104;
constexpr int kMaskCombo = 3200;
constexpr int kBezelCheck = 3201;
constexpr int kIdStatusBar = 1200;
constexpr int kIdViewResBase = 1210;
struct ViewResPreset {
  int w;
  int h;
  const wchar_t* label;
};
constexpr ViewResPreset kViewRes[] = {
    {640, 480, L"640 x 480 (4:3)"},
    {800, 600, L"800 x 600 (4:3)"},
    {960, 720, L"960 x 720 (4:3)"},
    {1024, 768, L"1024 x 768 (4:3)"},
    {1280, 960, L"1280 x 960 (4:3)"},
    {1440, 1080, L"1440 x 1080 (4:3)"},
};
constexpr int kViewResCount = static_cast<int>(sizeof(kViewRes) / sizeof(kViewRes[0]));
constexpr int kDefaultViewResIdx = 2;  // 960 x 720 (4:3)
constexpr int kIdPrnOn = 1301;
constexpr int kIdPrnFolder = 1302;
constexpr int kIdPrnLast = 1303;
constexpr int kIdPrnPdfDialog = 1304;
constexpr int kIdPrnSaveNow = 1305;
constexpr int kIdPrnModelBase = 1310;
constexpr int kIdPrnModelLast = 1323;
constexpr int kIdOpenDisksWindow = 1400;
constexpr int kIdDrv1 = 1401;
constexpr int kIdDrv4 = 1404;
constexpr int kIdDfInsert = 1410;
constexpr int kIdDfEject = 1420;
constexpr int kIdDiskTurboFloppy = 1430;
constexpr int kIdHdAttach = 1500;
constexpr int kIdHdDetach = 1505;
constexpr int kIdHdRo = 1510;
constexpr int kIdHdInfo = 1520;
constexpr int kIdHdRestoreDefault = 1525;
constexpr int kIdHdTurbo = 1530;
constexpr int kIdCdEnabled = 1540;
constexpr int kIdCdInsert = 1541;
constexpr int kIdCdEject = 1542;
constexpr int kIdCdInfo = 1543;
constexpr int kIdEmuTurboFloppy = 1040;
constexpr int kIdEmuTurboHd = 1041;
constexpr int kIdMkAdf = 1601;
constexpr int kIdMkHdf = 1602;
constexpr int kIdMkHdf2 = 1603;
constexpr int kIdMkAdfFfs = 1604;
constexpr int kIdMkAdfHdFfs = 1605;
constexpr int kIdPfsMountDisk = 1606;
constexpr int kIdPfsMountFullLha = 1607;
constexpr int kIdPfsMountSalvLha = 1608;
constexpr int kIdPfsViewManual = 1609;
constexpr int kIdOpenSwSearch = 1610;
constexpr int kIdRomSet = 1700;
constexpr int kIdRomBuilt = 1710;
constexpr int kIdRomA1000Boot = 1717;
constexpr int kIdRomKick11 = 1718;
constexpr int kIdRomKick12 = 1719;
constexpr int kIdRomKick13 = 1720;
constexpr int kIdRomKick204 = 1721;
constexpr int kIdRomKick205 = 1722;
constexpr int kIdRomKick31 = 1723;
constexpr int kIdRomKick30_A1200 = 1724;
constexpr int kIdRomKick31_A1200 = 1725;
constexpr int kIdRomKick31_A3000 = 1726;
constexpr int kIdRomKick30_A4000 = 1727;
constexpr int kIdRomKick31_A4000 = 1728;
constexpr int kIdRomKick31_A4000T = 1729;
constexpr int kIdRomKick32_Walker = 1730;
constexpr int kIdCpu7 = 1807;
constexpr int kIdCpu14 = 1814;
constexpr int kIdCpu28 = 1828;
constexpr int kIdCpuJit66 = 1829;
constexpr int kIdCpuJitMax = 1830;
constexpr int kIdPort0 = 1900;
constexpr int kIdPort1 = 1910;
constexpr int kIdSideHd = 2000;
constexpr int kIdSideA530 = 2001;
constexpr int kIdSideNone = 2002;
constexpr int kIdFpu = 2003;
constexpr int kIdA530Ram = 2010;
constexpr int kIdA530Clk = 2020;
constexpr int kIdPc286 = 2030;
constexpr int kIdA600AccelNone = 2040;
constexpr int kIdA600AccelA620 = 2041;
constexpr int kIdA600AccelA630 = 2042;
constexpr int kIdA600AccelViper080 = 2043;
constexpr int kIdA620Ram = 2050;
constexpr int kIdA630Clk33 = 2060;
constexpr int kIdA630Clk50 = 2061;
constexpr int kIdA630Ram = 2070;
constexpr int kIdCdtvFmv = 2080;
constexpr int kIdCdtvExtFloppy = 2081;
constexpr int kIdMmuMapRom = 2082;
constexpr int kIdPcmciaNone = 2090;
constexpr int kIdPcmciaSram1 = 2091;
constexpr int kIdPcmciaSram2 = 2092;
constexpr int kIdPcmciaSram4 = 2093;
constexpr int kIdPcmciaFlash1 = 2094;
constexpr int kIdPcmciaFlash2 = 2095;
constexpr int kIdPcmciaFlash4 = 2096;
constexpr int kIdPcmciaWifi = 2097;
constexpr int kIdPcmciaFlashFile = 2098;
constexpr int kIdSideA570 = 2100;
constexpr int kIdA570Ram2MB = 2101;
constexpr int kIdA570UtilDisk = 2102;
constexpr int kIdA3000Clk16 = 2110;
constexpr int kIdA3000Clk25 = 2111;
constexpr int kIdA3000Clk33 = 2112;
constexpr int kIdA3000Chip1 = 2115;
constexpr int kIdA3000Chip2 = 2116;
constexpr int kIdA3000Fast2 = 2120;
constexpr int kIdA3000Fast4 = 2121;
constexpr int kIdA3000Fast8 = 2122;
constexpr int kIdA3000Fast16 = 2123;
constexpr int kIdA3000Z3_0 = 2130;
constexpr int kIdA3000Z3_8 = 2131;
constexpr int kIdA3000Z3_16 = 2132;
constexpr int kIdA3000Z3_32 = 2133;
constexpr int kIdA3000Z3_64 = 2134;
constexpr int kIdAmberFlicker = 2140;
constexpr int kIdHdFloppy = 2141;
constexpr int kIdA3000Tiga = 2142;
constexpr int kIdA3000TapeFile = 2143;
constexpr int kIdMoAttach = 2144;
constexpr int kIdMoEject = 2145;
constexpr int kIdCd32ExtFloppy = 2083;
constexpr int kIdA3kAccNone = 2200;
constexpr int kIdA3kAccGForce = 2201;
constexpr int kIdA3kAccApollo40 = 2202;
constexpr int kIdA3kAccApollo60 = 2203;
constexpr int kIdA3kAccA3640 = 2204;
constexpr int kIdA3kAccViper080 = 2205;
constexpr int kIdA3kAccBlizz4030 = 2206;
constexpr int kIdA3kAccCsMk2 = 2207;
constexpr int kIdA3kAccCsMk3 = 2208;
constexpr int kIdA3kAccCsPpc = 2209;
constexpr int kIdA3kAccMhz25 = 2210;
constexpr int kIdA3kAccMhz28 = 2211;
constexpr int kIdA3kAccMhz33 = 2212;
constexpr int kIdA3kAccMhz40 = 2213;
constexpr int kIdA3kAccMhz50 = 2214;
constexpr int kIdA3kAccMhz60 = 2215;
constexpr int kIdA3kAccMhz66 = 2216;
constexpr int kIdA3kAccRam0 = 2220;
constexpr int kIdA3kAccRam1 = 2221;
constexpr int kIdA3kAccRam2 = 2222;
constexpr int kIdA3kAccRam4 = 2223;
constexpr int kIdA3kAccRam8 = 2224;
constexpr int kIdA3kAccRam16 = 2225;
constexpr int kIdA3kAccRam32 = 2226;
constexpr int kIdA3kAccRam64 = 2227;
constexpr int kIdA3kAccRam128 = 2228;
constexpr int kIdA3kDiskGForce = 2230;
constexpr int kIdA3kDiskApollo = 2231;
constexpr int kIdA3kDiskA3640 = 2232;
constexpr int kIdA1000_A1050 = 2240;
constexpr int kIdA1000FastNone = 2241;
constexpr int kIdA1000FastMicron = 2242;
constexpr int kIdA1000FastGarg10 = 2243;
constexpr int kIdA1000FastGarg15 = 2244;
constexpr int kIdA1000FastGarg20 = 2245;
constexpr int kIdA1000FastGarg40 = 2246;
constexpr int kIdA1000FastGarg80 = 2247;
constexpr int kIdA500TrapNone = 2250;
constexpr int kIdA500TrapA501 = 2251;
constexpr int kIdA500TrapA501P = 2252;
constexpr int kIdA500TrapMTec2M = 2253;
constexpr int kIdA500FastNone = 2254;
constexpr int kIdA500FastMicron = 2255;
constexpr int kIdA500FastExp2 = 2256;
constexpr int kIdA500FastExp4 = 2257;
constexpr int kIdA500FastExp8 = 2258;
constexpr int kIdExp8000Cpu00 = 2260;
constexpr int kIdExp8000Cpu10 = 2261;
constexpr int kIdExp8000FpuNone = 2262;
constexpr int kIdExp8000Fpu12 = 2263;
constexpr int kIdExp8000Fpu16 = 2264;
constexpr int kIdExp8000Fpu25 = 2265;
constexpr int kIdA500A562Rtc = 2266;
constexpr int kIdA601None = 2270;
constexpr int kIdA601_512 = 2271;
constexpr int kIdA601_1024 = 2272;
constexpr int kIdZ2RamNone = 2280;
constexpr int kIdZ2RamA2052 = 2281;
constexpr int kIdZ2RamA2058_2 = 2282;
constexpr int kIdZ2RamA2058_4 = 2283;
constexpr int kIdZ2RamA2058_8 = 2284;
constexpr int kIdA2232Enable = 2285;
constexpr int kIdA2232OutFile = 2286;
constexpr int kIdA2232InFile = 2287;
constexpr int kIdA2232Disk = 2288;
constexpr int kIdA1200AccelNone = 2290;
constexpr int kIdA1200AccelVampire080 = 2291;
constexpr int kIdA1200VampRam16 = 2292;
constexpr int kIdA1200VampRam32 = 2293;
constexpr int kIdA1200VampRam64 = 2294;
constexpr int kIdA1200VampRam128 = 2295;
constexpr int kIdA4kAccNone = 2350;
constexpr int kIdA4kAccVampire080 = 2351;
constexpr int kIdA4kAccA3640 = 2352;
constexpr int kIdA4kAccApollo40 = 2353;
constexpr int kIdA4kAccApollo60 = 2354;
constexpr int kIdA4kAccGForce40 = 2355;
constexpr int kIdA4kAccGvp4060 = 2356;
constexpr int kIdA4kAccBlizz4030 = 2357;
constexpr int kIdA4kAccCsMk1 = 2358;
constexpr int kIdA4kAccCsMk2 = 2359;
constexpr int kIdA4kAccCsMk3 = 2360;
constexpr int kIdA4kAccCsPpc = 2361;
constexpr int kIdA4kAccRam0 = 2370;
constexpr int kIdA4kAccRam1 = 2371;
constexpr int kIdA4kAccRam2 = 2372;
constexpr int kIdA4kAccRam4 = 2373;
constexpr int kIdA4kAccRam8 = 2374;
constexpr int kIdA4kAccRam16 = 2375;
constexpr int kIdA4kAccRam32 = 2376;
constexpr int kIdA4kAccRam64 = 2377;
constexpr int kIdA4kAccRam128 = 2378;
constexpr int kIdA4kAccMhz25 = 2380;
constexpr int kIdA4kAccMhz28 = 2381;
constexpr int kIdA4kAccMhz33 = 2382;
constexpr int kIdA4kAccMhz40 = 2383;
constexpr int kIdA4kAccMhz50 = 2384;
constexpr int kIdA4kAccMhz60 = 2385;
constexpr int kIdA4kAccMhz66 = 2386;
constexpr int kIdA4kFast2 = 2390;
constexpr int kIdA4kFast4 = 2391;
constexpr int kIdA4kFast8 = 2392;
constexpr int kIdA4kFast16 = 2393;
constexpr int kIdCsCpu040 = 2400;
constexpr int kIdCsCpu060 = 2401;
constexpr int kIdPpcMhz150 = 2402;
constexpr int kIdPpcMhz180 = 2403;
constexpr int kIdPpcMhz200 = 2404;
constexpr int kIdPpcMhz233 = 2405;
constexpr int kIdCvPpcEnable = 2406;
constexpr int kIdAccelScsiEnable = 2407;
constexpr int kIdScsiHd0Attach = 2410;
constexpr int kIdScsiHd0Detach = 2411;
constexpr int kIdScsiHd1Attach = 2412;
constexpr int kIdScsiHd1Detach = 2413;
constexpr int kIdMkScsiHdf20 = 2414;
constexpr int kIdScsiHdRo = 29990;  // +0 and +1
constexpr int kIdMkScsiHdf40 = 2415;
constexpr int kIdMkScsiHdf80 = 2416;
constexpr int kIdMkScsiHdf160 = 2417;
constexpr int kIdMkScsiHdf500 = 2418;
constexpr int kIdDrvGvp4040 = 2420;
constexpr int kIdDrvGvp4060 = 2421;
constexpr int kIdDrvBlizz4030 = 2422;
constexpr int kIdDrvCsMk1 = 2423;
constexpr int kIdDrvCsMk2 = 2424;
constexpr int kIdDrvCsMk3 = 2425;
constexpr int kIdDrvCsPpc = 2426;
constexpr int kIdDrvCvPpc = 2427;
constexpr int kIdDrvPowerUpUtils = 2428;
constexpr int kIdManGvp4040 = 2430;
constexpr int kIdManGvp4060 = 2431;
constexpr int kIdManBlizz4030 = 2432;
constexpr int kIdManCsMk1 = 2433;
constexpr int kIdManCsMk2 = 2434;
constexpr int kIdManCsMk3 = 2435;
constexpr int kIdManCsPpc = 2436;
constexpr int kIdManCvPpc = 2437;
constexpr int kIdManPowerUpGuide = 2438;
constexpr int kIdOpenPowerUpSite = 2439;
constexpr int kIdOpenModelCarousel = 2440;
constexpr int kIdMountLha0 = 2441;
constexpr int kIdMountLha1 = 2442;
constexpr int kIdA1200AccelBlizzPpc = 2445;
constexpr int kIdA1200VampRam4 = 2446;
constexpr int kIdA1200VampRam8 = 2447;
constexpr int kIdA1200VampRam256 = 2448;
constexpr int kIdBlizzPpc68kLC040 = 2450;
constexpr int kIdBlizzPpc68k040 = 2451;
constexpr int kIdBlizzPpc68k060 = 2452;
constexpr int kIdBlizzPpc603e160 = 2453;
constexpr int kIdBlizzPpc603e200 = 2454;
constexpr int kIdBlizzPpc603e240 = 2455;
constexpr int kIdBlizzPpc603e250 = 2456;
constexpr int kIdBlizzPpc68kMhz25 = 2457;
constexpr int kIdBlizzPpc68kMhz33 = 2458;
constexpr int kIdBlizzPpc68kMhz40 = 2459;
constexpr int kIdBlizzPpc68kMhz50 = 2460;
constexpr int kIdBlizzPpc68kMhz60 = 2461;
constexpr int kIdBlizzPpc68kMhz66 = 2462;
constexpr int kIdDrvBlizzPpc = 2463;
constexpr int kIdManBlizzPpc = 2464;
constexpr int kIdCbmScsiNone = 2470;
constexpr int kIdCbmScsiA2090 = 2471;
constexpr int kIdCbmScsiA2090A = 2472;
constexpr int kIdCbmScsiA2090B = 2473;
constexpr int kIdCbmScsiA2091 = 2474;
constexpr int kIdCbmScsiA4091 = 2475;
constexpr int kIdA2091Ram0 = 2476;
constexpr int kIdA2091Ram512 = 2477;
constexpr int kIdA2091Ram1024 = 2478;
constexpr int kIdA2091Ram2048 = 2479;
constexpr int kIdCdtvScsiEnable = 2480;
constexpr int kIdA570ScsiEnable = 2481;
constexpr int kIdA2031Video = 2482;
constexpr int kIdA520Modulator = 2483;
constexpr int kIdCd32Fmv = 2484;
constexpr int kIdDrvCbmA2090 = 2490;
constexpr int kIdDrvCbmA2090A = 2491;
constexpr int kIdDrvCbmA2090B = 2492;
constexpr int kIdDrvCbmA2091 = 2493;
constexpr int kIdDrvCbmA4091 = 2494;
constexpr int kIdDrvCbmA570 = 2495;
constexpr int kIdDrvCbmCdtvScsi = 2496;
constexpr int kIdDrvCbmCd32Fmv = 2497;
constexpr int kIdManCbmA2090 = 2500;
constexpr int kIdManCbmA2090A = 2501;
constexpr int kIdManCbmA2090B = 2502;
constexpr int kIdManCbmA2091 = 2503;
constexpr int kIdManCbmA4091 = 2504;
constexpr int kIdManCbmA570 = 2505;
constexpr int kIdManCbmCdtvScsi = 2506;
constexpr int kIdManCbmA2031 = 2507;
constexpr int kIdManCbmA520 = 2508;
constexpr int kIdManCbmCd32Fmv = 2509;
constexpr int kIdA3kAccExtraBase = 2510;  // 2510..2513 -> a3000_accel = 10..13 (PowerChanger, WarpEngine, Mercury, PP&S 3040)
constexpr int kIdA3kAccExtraLast = 2513;
constexpr int kIdA3kAccDrv0 = 2520;
constexpr int kIdA3kAccDrv1 = 2521;
constexpr int kIdA3kAccPkg = 2522;
constexpr int kIdA3kAccMan = 2523;
constexpr int kIdA3kAccPdf = 2524;
constexpr int kIdMicronikZ3iEnable = 2530;
constexpr int kIdMicronikZ3iRam0 = 2531;  // 2531..2534 -> 0, 2, 4, 8 MB
constexpr int kIdMicronikZ3iRam8 = 2534;
constexpr int kIdMicronikZ3iScsi = 2535;
constexpr int kIdMicronikZ3iDrv0 = 2536;
constexpr int kIdMicronikZ3iDms1 = 2537;
constexpr int kIdMicronikZ3iMan = 2538;
constexpr int kIdMicronikZ3iPdf1 = 2539;
constexpr int kIdMicronikZ3iPdf2 = 2540;
constexpr int kIdRtgMountPromLha = 2541;
constexpr int kIdRtgMountVoodooLha = 2542;
constexpr int kIdRtgMountWarp3dLha = 2543;
constexpr int kIdRtgMountWarp3dPpc = 2544;
constexpr int kIdRtgInsertWarp3dAdf = 2545;
constexpr int kIdRtgInsertP96Adf = 2546;
constexpr int kIdRtgInsertCgx3Adf = 2547;
constexpr int kIdRtgInsertCgx4Adf = 2548;
constexpr int kIdRtgMountCgx3Lha = 2549;
constexpr int kIdA4kAccExtraBase = 2550;  // 2550..2558 -> a4000_accel = 12..20
constexpr int kIdA4kAccExtraLast = 2558;
constexpr int kIdA4kAccDrv0 = 2560;
constexpr int kIdA4kAccDrv1 = 2561;
constexpr int kIdA4kAccPkg = 2562;
constexpr int kIdA4kAccMan = 2563;
constexpr int kIdA4kAccPdf = 2564;
constexpr int kIdCpuOvrAuto = 2300;   // 2300..2314: Auto, 68000, 68EC000, 68010, 68EC020, 68020, 68EC030, 68030, 68EC040, 68LC040, 68040, 68EC060, 68LC060, 68060, 68080
constexpr int kIdCpuOvrLast = 2314;
constexpr int kIdCpuChoice = 9100;    // 9100..9104: a500::CpuChoice
constexpr int kIdFpuOvrAuto = 2320;   // 2320..2324: Auto, None, 68881, 68882, Internal
constexpr int kIdFpuOvrLast = 2324;
constexpr int kIdMmuOvrAuto = 2330;   // 2330..2335: Auto, None, 68451, 68851 (68551), 68461, Internal
constexpr int kIdMmuOvrLast = 2335;
constexpr int kIdWalkerCpu33 = 2338;
constexpr int kIdWalkerCpu40 = 2339;
constexpr int kIdWalkerFpu = 2340;
constexpr int kIdWalkerRam0 = 2341;   // 2341..2347: 0, 4, 8, 16, 32, 64, 96 MB Toni Dual-SIMM Fast RAM
constexpr int kIdWalkerRam4 = 2342;
constexpr int kIdWalkerRam8 = 2343;
constexpr int kIdWalkerRam16 = 2344;
constexpr int kIdWalkerRam32 = 2345;
constexpr int kIdWalkerRam64 = 2346;
constexpr int kIdWalkerRam96 = 2347;
constexpr int kIdWalkerManual = 2348;
constexpr int kIdWalkerMountWb0 = 2349;
constexpr int kIdRtgCardNone = 2600;  // 2600 = None, 2601..2635 = All 35 RTG cards (incl. WinUAE UAEGFX & 3dfx Voodoo PCI)
constexpr int kIdRtgCardLast = 2635;
constexpr int kIdRtgVramDef = 2730;
constexpr int kIdRtgVram1 = 2731;
constexpr int kIdRtgVram2 = 2732;
constexpr int kIdRtgVram4 = 2733;
constexpr int kIdRtgVram8 = 2734;
constexpr int kIdRtgVram16 = 2735;
constexpr int kIdRtgVram32 = 2736;
constexpr int kIdRtgVram64 = 2737;
constexpr int kIdRtgInsertDrv0 = 2640;
constexpr int kIdRtgInsertDrv1 = 2641;
constexpr int kIdRtgMountLhaP2 = 2642;
constexpr int kIdRtgMountLhaP4 = 2643;
constexpr int kIdRtgMountLhaRet = 2644;
constexpr int kIdRtgViewManual = 2645;
constexpr int kIdRtgViewPdf = 2646;
constexpr int kIdRtgOpenFolder = 2647;
constexpr int kIdRtgMountLhaSaga = 2648;
constexpr int kIdRtgMountLhaP96 = 2649;
constexpr int kIdRtgDrvBase = 2650;   // 2651..2684 = Insert specific RTG card driver disk
constexpr int kIdRtgManBase = 2750;   // 2751..2784 = View specific RTG card manual
constexpr int kIdOpenExpansionsWindow = 2719;
constexpr int kIdBrowseExpansionRom = 2720;
constexpr int kIdNetCardNone = 2800;  // 2800 = None, 2801..2831 = All 29 Network cards + MNT ZZ9000 Ethernet + PiStorm RPi 3A+ WiFi
constexpr int kIdNetCardLast = 2831;
constexpr int kIdBsdSocket = 2838;
constexpr int kIdNetA2065Emu = 2839;
constexpr int kIdNetA560Ram0 = 2920;
constexpr int kIdNetA560Ram512 = 2921;
constexpr int kIdNetA560Ram1024 = 2922;
constexpr int kIdNetQNet1200Ram0 = 2923;
constexpr int kIdNetQNet1200Ram2 = 2924;
constexpr int kIdNetQNet1200Ram4 = 2925;
constexpr int kIdNetQNet1200Ram8 = 2926;
constexpr int kIdNetQNet1200Fpu = 2927;
constexpr int kIdPegRadeon9200 = 2940;
constexpr int kIdPegRadeon9250 = 2941;
constexpr int kIdPegRam512 = 2942;
constexpr int kIdPegRam1024 = 2943;
constexpr int kIdSamGfxSm502 = 2950;
constexpr int kIdSamGfxRad512 = 2951;
constexpr int kIdSamGfxRad1G = 2952;
constexpr int kIdSamClk1100 = 2953;
constexpr int kIdSamClk1150 = 2954;
constexpr int kIdSamAudAlc655 = 2955;
constexpr int kIdSamAudEnvy24 = 2956;
constexpr int kIdSamSata3512 = 2957;
constexpr int kIdSamSata3114 = 2958;
constexpr int kIdNetInsertDrv0 = 2840;
constexpr int kIdNetInsertDrv1 = 2841;
constexpr int kIdNetMountLhaAriadne = 2842;
constexpr int kIdNetMountLhaAriadne2 = 2843;
constexpr int kIdNetMountLhaQuickNet = 2844;
constexpr int kIdNetViewManual = 2845;
constexpr int kIdNetViewPdf = 2846;
constexpr int kIdNetDrvBase = 2850;   // 2851..2881 = Insert specific Network card driver disk
constexpr int kIdNetManBase = 2880;   // 2881..2911 = View specific Network card manual
constexpr int kIdScsiCardNone = 5000; // 5000 = None, 5001..5229 = All 228 Storage cards + PiStorm Broadcom SDHC/PiSCSI
constexpr int kIdScsiCardLast = 5229;
constexpr int kIdScsiCardRam0 = 5230;
constexpr int kIdScsiCardRam2 = 5231;
constexpr int kIdScsiCardRam4 = 5232;
constexpr int kIdScsiCardRam8 = 5233;
constexpr int kIdScsiCardInsertDrv0 = 5240;
constexpr int kIdScsiCardInsertDrv1 = 5241;
constexpr int kIdScsiCardMountPkg = 5242;
constexpr int kIdScsiCardViewMan = 5243;
constexpr int kIdScsiCardViewPdf = 5244;
constexpr int kIdCatweaselMount0 = 5245;
constexpr int kIdCatweaselMount1 = 5246;
constexpr int kIdCatweaselMountSample = 5247;
constexpr int kIdRamCardNone = 6000;  // 6000 = None, 6001..6427 = All 427 Memory cards from amiga.resource.cx/dir/ram
constexpr int kIdRamCardLast = 6427;
constexpr int kIdRamCardSz0 = 6430;   // 6430..6435 = 6 selectable capacity presets
constexpr int kIdRamCardSz5 = 6435;
constexpr int kIdRamCardPcmcia = 6440;
constexpr int kIdRamCardFpu = 6441;
constexpr int kIdRamCardFpuMhz0 = 6442;
constexpr int kIdRamCardFpuMhz5 = 6447;
constexpr int kIdRamCardInsertDrv0 = 6450;
constexpr int kIdRamCardInsertDrv1 = 6451;
constexpr int kIdRamCardMountPkg = 6452;
constexpr int kIdRamCardViewMan = 6453;
constexpr int kIdRamCardViewPdf = 6454;
constexpr int kIdAudioCardNone = 7000;  // 7000 = None, 7001..7136 = All 134 Audio cards + MNT ZZ9000AX + PiStorm Pi-AHI
constexpr int kIdAudioCardLast = 7136;
constexpr int kIdAudioSrcMic = 7140;
constexpr int kIdAudioSrcTone = 7141;
constexpr int kIdAudioSrcPaula = 7142;
constexpr int kIdAudioGain50 = 7145;
constexpr int kIdAudioGain100 = 7146;
constexpr int kIdAudioGain150 = 7147;
constexpr int kIdAudioGain200 = 7148;
constexpr int kIdAudioInsertDrv0 = 7150;
constexpr int kIdAudioInsertDrv1 = 7151;
constexpr int kIdAudioMountPkg = 7152;
constexpr int kIdAudioViewMan = 7153;
constexpr int kIdAudioViewPdf = 7154;
constexpr int kIdMiscProcNone = 8000;   // 8000 = None, 8001..8220 = All 214 CPU/FPU cards + 6 PiStorm models (215..220)
constexpr int kIdMiscProcLast = 8220;
constexpr int kIdMiscProcMhz0 = 8250;   // 8250..8259 = 7, 14, 17, 20, 25, 30, 40, 50, 66, 100 MHz
constexpr int kIdMiscProcMhzLast = 8259;
constexpr int kIdMiscProcRam0 = 8260;   // 8260..8270 = 0, 1, 2, 4, 8, 11, 16, 32, 64, 128, 256 MB
constexpr int kIdMiscProcRamLast = 8270;
constexpr int kIdMiscProcFpu = 8271;
constexpr int kIdMiscProcDrv0 = 8272;
constexpr int kIdMiscProcDrv1 = 8273;
constexpr int kIdMiscProcPkg = 8274;
constexpr int kIdMiscProcMan = 8275;
constexpr int kIdMiscProcPdf = 8276;
constexpr int kIdUsbIoNone = 8300;      // 8300 = None, 8301..8319 = All 18 USB & Multi-I/O cards + MNT ZZ9000 USB
constexpr int kIdUsbIoLast = 8319;
constexpr int kIdUsbIoAttach = 8320;
constexpr int kIdUsbIoDetach = 8321;
constexpr int kIdUsbIoDrv0 = 8322;
constexpr int kIdUsbIoDrv1 = 8323;
constexpr int kIdUsbIoPkg = 8324;
constexpr int kIdUsbIoMan = 8325;
constexpr int kIdUsbIoPdf = 8326;
constexpr int kIdExpWinAdd = 8400;
constexpr int kIdExpWinAddReset = 8401;
constexpr int kIdExpWinRestore = 8402;
constexpr int kIdExpWinCancel = 8403;
constexpr int kIdSnapSaveDefault = 8404;
constexpr int kIdSnapLoadDefault = 8405;
constexpr int kIdSnapSaveFile = 8406;
constexpr int kIdSnapLoadFile = 8407;
constexpr int kIdBridgeNone = 8500;           // 8500 = None, 8501..8524 = All 24 Bridgeboard & CoProc cards
constexpr int kIdBridgeLast = 8524;
constexpr int kIdBridgePcHdC = 8530;          // Browse custom PC Hard Drive C: (.img/.hdf)
constexpr int kIdBridgePcHdFreedos = 8531;    // Use / Reset 20 MB FreeDOS Hard Drive C:
constexpr int kIdBridgePcHostD = 8532;        // Select 2nd PC Hard Drive D: Host Transfer Folder
constexpr int kIdBridgePcCdromE = 8533;       // Toggle PC Shared CD-ROM Drive E:
constexpr int kIdBridgeOpenConsole = 8534;    // Open Interactive PC / Bridgeboard Console Window
constexpr int kIdBridgeDrv0 = 8535;
constexpr int kIdBridgeDrv1 = 8536;
constexpr int kIdBridgePkg = 8537;
constexpr int kIdBridgeMan = 8538;
constexpr int kIdBridgePdf = 8539;
constexpr int kIdAmigaHostFolderAttach = 8540;  // Attach Host Folder as AmigaOS Hard Drive (DH1:/HostShared)
constexpr int kIdOpenSharedFolder = 8549;      // The folder that the Amiga sees as PC:
constexpr int kIdAmigaHostFolderDetach = 8541;
constexpr int kIdZz9000EnableSuite = 8550;
constexpr int kIdZz9000axToggle = 8551;
constexpr int kIdZz9000MountLha = 8552;
constexpr int kIdZz9000InsertAdf0 = 8553;
constexpr int kIdZz9000PdfMain = 8554;
constexpr int kIdZz9000PdfAx = 8555;
constexpr int kIdZz9000PdfA500 = 8556;
constexpr int kIdPiStormEnableSuite = 8560;
constexpr int kIdPiStormInsertAdf0 = 8561;
constexpr int kIdPiStormMountTools = 8562;
constexpr int kIdPiStormOpenSd = 8563;
constexpr int kIdPiStormPdfMan = 8564;
constexpr int kIdPiStormTxtMan = 8565;
constexpr int kIdCoffinMountAdf0 = 8566;
constexpr int kIdCoffinAttachHd = 8567;
constexpr int kIdMiscExpNone = 8600;          // 8600 = None, 8601..8708 = MiscExpansionCard 1..108 (amiga.resource.cx/dir/misc + tablets + smartport)
constexpr int kIdMiscExpLast = 8708;
constexpr int kIdMiscExpDrv0 = 8710;
constexpr int kIdMiscExpDrv1 = 8711;
constexpr int kIdMiscExpPkg = 8712;
constexpr int kIdMiscExpMan = 8713;
constexpr int kIdMiscExpPdf = 8714;
constexpr int kIdMiscExpFreeze = 8715;
constexpr int kIdMiscExpSmartGain0 = 8716;
constexpr int kIdMiscExpSmartGain1 = 8717;
constexpr int kIdMiscExpSmartGain2 = 8718;
constexpr int kIdMiscExpSmartDualTrig = 8719;
constexpr int kIdMiscExpSmartMouse0 = 8720;
constexpr int kIdMiscExpSmartMouse1 = 8721;
constexpr int kIdMiscExpSmartMouse2 = 8722;
constexpr int kIdMiscExpSmartCenterTrim = 8723;
constexpr int kIdSysBoardNone = 8750;         // 8750 = None, 8751..8761 = AmigaSystemBoard 1..11 (amiga.resource.cx/dir/system)
constexpr int kIdSysBoardLast = 8761;
constexpr int kIdSysBoardCoin1 = 8770;
constexpr int kIdSysBoardCoin2 = 8771;
constexpr int kIdSysBoardStart1 = 8772;
constexpr int kIdSysBoardStart2 = 8773;
constexpr int kIdSysBoardService = 8774;
constexpr int kIdSysBoardNextSlot = 8775;
constexpr int kIdSysBoardBrowseRom = 8776;
constexpr int kIdSysBoardDefRom = 8777;
constexpr int kIdSysBoardDrv0 = 8778;
constexpr int kIdSysBoardDrv1 = 8779;
constexpr int kIdSysBoardMan = 8780;
constexpr int kIdSysBoardPdf = 8781;
constexpr int kIdSysBoardZip = 8782;
constexpr int kIdOpenBookshelf = 8790;
constexpr int kIdOpenOnlineBooksSearch = 8791;
constexpr int kIdOpenDocsFolder = 8792;
constexpr int kIdOpenManualsFolder = 8793;
constexpr int kIdBusboardNone = 8800;          // 8800 = None, 8801..8812 = PciBusBoard 1..12
constexpr int kIdBusboardLast = 8812;
constexpr int kIdBusboardDrv0 = 8815;
constexpr int kIdBusboardDrv1 = 8816;
constexpr int kIdBusboardPkg = 8817;
constexpr int kIdBusboardMan = 8818;
constexpr int kIdBusboardPdf = 8819;
constexpr int kIdPciGpuNone = 8820;            // 8820 = None, 8821..8829 = PCI Slot 0 GPU 1..9
constexpr int kIdPciGpuLast = 8829;
constexpr int kIdPciSndNone = 8830;            // 8830 = None, 8831..8833 = PCI Slot 1 Sound 1..3
constexpr int kIdPciSndLast = 8833;
constexpr int kIdPciNetNone = 8840;            // 8840 = None, 8841..8843 = PCI Slot 2 Network 1..3
constexpr int kIdPciNetLast = 8843;
constexpr int kIdPciUsbNone = 8850;            // 8850 = None, 8851..8853 = PCI Slot 3 USB/IDE/TV 1..3
constexpr int kIdPciUsbLast = 8853;
constexpr int kIdSecExpBase = 8860;            // 8860..8865 = Secondary Expansion bit toggles 0..5
constexpr int kIdSecExpLast = 8865;
constexpr int kIdChipsetPresetAuto = 8900;     // 8900..8907 = Core Chipset Architecture Presets
constexpr int kIdChipsetPresetA1000Early = 8901;
constexpr int kIdChipsetPresetOcsPal = 8902;
constexpr int kIdChipsetPresetOcsNtsc = 8903;
constexpr int kIdChipsetPresetEcs1M = 8904;
constexpr int kIdChipsetPresetEcs2M = 8905;
constexpr int kIdChipsetPresetAga = 8906;
constexpr int kIdChipsetPresetSaga = 8907;
constexpr int kIdAgnusBase = 8910;             // 8910..8921 = Agnus / Fat Agnus / Super Agnus / Alice (0..11)
constexpr int kIdAgnusLast = 8921;
constexpr int kIdDeniseBase = 8930;            // 8930..8936 = Denise / Super Denise / Lisa (0..6)
constexpr int kIdDeniseLast = 8936;
constexpr int kIdPaulaBase = 8940;             // 8940..8944 = Paula (0..4)
constexpr int kIdPaulaLast = 8944;
constexpr int kIdGaryBase = 8950;              // 8950..8957 = Gary / Fat Gary / Gayle / Akiko / Walker Toni FPGA (0..7)
constexpr int kIdGaryLast = 8957;
constexpr int kIdRamseyBase = 8960;            // 8960..8962 = Ramsey Memory Controller (0..2)
constexpr int kIdRamseyLast = 8962;
constexpr int kIdDmacBase = 8970;              // 8970..8973 = DMAC / Super DMAC (0..3)
constexpr int kIdDmacLast = 8973;
constexpr int kIdBusterBase = 8980;            // 8980..8984 = Buster / Super Buster (0..4)
constexpr int kIdBusterLast = 8984;
constexpr int kIdChipsetInspector = 8990;      // Running System Monitor (Chipset, Memory, AutoConfig & CPU)
constexpr int kIdOpenAsmIde = 8991;            // 680x0 Assembler IDE, Disassembler, Machine Code Monitor & Debugger
constexpr int kIdEnterDebugger = 8992;         // Break into 680x0 Live Debugger at current PC
constexpr int kIdOpenDeveloperFolder = 8993;   // Open developer/ Folder (SDKs 1.3-3.9, RKM Manuals & Abacus Books)
constexpr int kIdMountNdkBase = 8994;          // 8994..8998 = Mount AmigaOS NDK 1.3 / 2.04 / 3.0 / 3.1 / 3.9 SDK Disk in DF0:

a500::Config g_cfg;
a500::Config g_exp_saved_cfg;
int g_active_model_id = 0;
bool g_exp_staging_mode = false;
a500::VideoSettings g_video;
a500::VideoProcessor g_vproc;
a500::Bezel1084 g_bezel;
a500::VideoD3D11 g_d3d;
bool g_d3d_tried = false;
std::vector<uint32_t> g_present;
std::vector<uint32_t> g_pre_fx;
std::vector<uint32_t> g_scaled;
std::vector<uint32_t> g_bezel_out;
std::vector<uint32_t> g_resample_scratch;
std::unique_ptr<a500::Machine> g_mac;
std::unique_ptr<a500::PrintSpool> g_print;
bool g_paused = false;
bool g_startup_screen = true;
bool g_startup_btn_hover = false;
RECT g_startup_btn_crt_rc{};
ULONGLONG g_startup_t0_ms = 0;
ULONGLONG g_video_input_osd_until_ms = 0;
std::wstring g_video_input_osd_text;
HWND g_hwnd = nullptr;
HWND g_fx = nullptr;
HWND g_disks_wnd = nullptr;
HMENU g_menu = nullptr;
bool g_all_menus = false;  // all_menus=1 in a500-roms.ini: the full menu bar
bool g_status_bar = true;
bool g_key_down[128]{};
bool g_mouse_captured = false;
bool g_swallow_capture_click = false;
int g_capture_cx = 0;
int g_capture_cy = 0;
int g_mouse_dx = 0;
int g_mouse_dy = 0;

// Shared-mode WASAPI with a lock-protected ring buffer and fractional linear resampler
// synchronized to Paula's exact sample rate (~44,336.19 Hz PAL / ~44,744.31 Hz NTSC).
//
// The queue starts short, for low latency. Each time it runs dry, because the PC was too busy to keep up,
// it is made longer, and it shrinks again after a while without trouble.
struct WasapiOut {
  static constexpr size_t kRingCap = 16384;
  static constexpr size_t kMinTarget = 1800;   // ~40 ms
  static constexpr size_t kMaxTarget = 8100;   // ~180 ms
  static constexpr size_t kTargetStep = 900;   // ~20 ms
  static constexpr ULONGLONG kCalmMs = 30000;  // without a gap before the queue gets shorter
  struct Pair {
    int16_t l = 0;
    int16_t r = 0;
  };
  CRITICAL_SECTION cs{};
  Pair ring[kRingCap]{};
  size_t rpos = 0;
  size_t wpos = 0;
  size_t count = 0;
  double src_rate = 3546895.0 / 80.0;
  double phase = 0.0;
  Pair s0;
  Pair s1;
  bool primed = false;
  size_t target = kMinTarget;  // pairs to keep queued
  ULONGLONG calm_since = 0;
  HANDLE stop = nullptr;
  HANDLE thread = nullptr;
  bool ready = false;

  void start() {
    InitializeCriticalSection(&cs);
    stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    thread = CreateThread(nullptr, 0, &WasapiOut::entry, this, 0, nullptr);
    SetThreadPriority(thread, THREAD_PRIORITY_TIME_CRITICAL);
    ready = true;
  }

  void clear() {
    if (!ready) return;
    EnterCriticalSection(&cs);
    rpos = wpos = count = 0;
    phase = 0.0;
    primed = false;
    LeaveCriticalSection(&cs);
  }

  // pcm holds left/right pairs.
  void submit(const std::vector<int16_t>& pcm, double rate = 3546895.0 / 80.0) {
    if (!ready || pcm.empty()) return;
    EnterCriticalSection(&cs);
    if (rate > 8000.0) src_rate = rate;
    // Drop the oldest sound if far too much is queued, so that it does not lag behind the picture.
    const size_t max_keep = target + 4096;
    const size_t pairs = pcm.size() / 2;
    if (count + pairs > max_keep) {
      size_t drop = (count + pairs) - max_keep;
      if (drop >= count) {
        rpos = wpos = count = 0;
      } else {
        rpos = (rpos + drop) % kRingCap;
        count -= drop;
      }
    }
    for (size_t i = 0; i < pairs; ++i) {
      ring[wpos] = {pcm[i * 2], pcm[i * 2 + 1]};
      wpos = (wpos + 1) % kRingCap;
      if (count < kRingCap) {
        ++count;
      } else {
        rpos = (rpos + 1) % kRingCap;
      }
    }
    LeaveCriticalSection(&cs);
  }

  // More sound is needed to keep the queue at its length.
  bool hungry() {
    if (!ready) return false;
    EnterCriticalSection(&cs);
    const bool low = count < target;
    LeaveCriticalSection(&cs);
    return low;
  }

  void shutdown() {
    if (stop) SetEvent(stop);
    if (thread) {
      WaitForSingleObject(thread, 2000);
      CloseHandle(thread);
      thread = nullptr;
    }
    if (stop) {
      CloseHandle(stop);
      stop = nullptr;
    }
    if (ready) DeleteCriticalSection(&cs);
    ready = false;
  }

  Pair pop_locked() {
    if (count == 0) return s1;
    const Pair v = ring[rpos];
    rpos = (rpos + 1) % kRingCap;
    --count;
    return v;
  }

  static DWORD WINAPI entry(void* self) { return static_cast<WasapiOut*>(self)->run(); }

  DWORD run() {
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return 0;
    // Windows gives threads registered for audio time even when every core is busy.
    using Register = HANDLE(WINAPI*)(LPCWSTR, LPDWORD);
    if (const HMODULE avrt = LoadLibraryW(L"avrt.dll")) {
      const auto add = reinterpret_cast<Register>(reinterpret_cast<void*>(GetProcAddress(avrt, "AvSetMmThreadCharacteristicsW")));
      DWORD task = 0;
      if (add) add(L"Pro Audio", &task);
    }
    // Opens the default device again after it was unplugged or changed.
    do {
      play();
    } while (WaitForSingleObject(stop, 500) == WAIT_TIMEOUT);
    if (SUCCEEDED(hr)) CoUninitialize();
    return 0;
  }

  // Plays on the current default device until told to stop or the device goes away.
  void play() {
    HRESULT hr;
    IMMDeviceEnumerator* en = nullptr;
    IMMDevice* dev = nullptr;
    IAudioClient* client = nullptr;
    IAudioRenderClient* render = nullptr;
    WAVEFORMATEX* mix = nullptr;
    hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
                          reinterpret_cast<void**>(&en));
    if (FAILED(hr)) goto done;
    hr = en->GetDefaultAudioEndpoint(eRender, eConsole, &dev);
    if (FAILED(hr)) goto done;
    hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
    if (FAILED(hr)) goto done;
    hr = client->GetMixFormat(&mix);
    if (FAILED(hr)) goto done;
    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, 0, 1000000, 0, mix, nullptr);
    if (FAILED(hr)) goto done;
    hr = client->GetService(__uuidof(IAudioRenderClient), reinterpret_cast<void**>(&render));
    if (FAILED(hr)) goto done;
    client->Start();
    while (WaitForSingleObject(stop, 4) == WAIT_TIMEOUT) {
      UINT32 pad = 0;
      if (FAILED(client->GetCurrentPadding(&pad))) break;
      UINT32 frames = 0;
      client->GetBufferSize(&frames);
      // The device's own buffer is filled to half, or to the top while the PC is struggling.
      if (target < kMaxTarget / 2) frames /= 2;
      const UINT32 want = frames > pad ? frames - pad : 0;
      if (!want) continue;
      BYTE* data = nullptr;
      if (FAILED(render->GetBuffer(want, &data))) break;

      const int ch = mix->nChannels ? mix->nChannels : 2;
      const double dst_rate = mix->nSamplesPerSec ? static_cast<double>(mix->nSamplesPerSec) : 48000.0;
      const bool flt = mix->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
                       (mix->wFormatTag == WAVE_FORMAT_EXTENSIBLE && mix->wBitsPerSample == 32);

      EnterCriticalSection(&cs);
      if (!primed) {
        if (count >= target) {
          s0 = pop_locked();
          s1 = pop_locked();
          phase = 0.0;
          primed = true;
          calm_since = GetTickCount64();
        }
      } else if (target > kMinTarget && GetTickCount64() - calm_since > kCalmMs) {
        target -= kTargetStep;
        calm_since = GetTickCount64();
      }
      // Gentle adaptive rate control (±0.6%) keeps the queue near its target length.
      double adj = 1.0 + std::clamp((static_cast<double>(count) - static_cast<double>(target)) / 160000.0, -0.006, 0.006);
      double step = (src_rate / dst_rate) * adj;

      for (UINT32 i = 0; i < want; ++i) {
        Pair s;
        if (primed) {
          while (phase >= 1.0) {
            phase -= 1.0;
            if (count > 0) {
              s0 = s1;
              s1 = pop_locked();
            } else {
              // Buffer ran dry (e.g. paused); decay smoothly toward 0 to avoid clicks or loops.
              s0 = s1;
              s1 = {static_cast<int16_t>(s1.l * 31 / 32), static_cast<int16_t>(s1.r * 31 / 32)};
              if (std::abs(s1.l) < 4 && std::abs(s1.r) < 4) {
                s0 = s1 = {};
                primed = false;
                target = std::min(target + kTargetStep, kMaxTarget);
              }
            }
          }
          s.l = static_cast<int16_t>(s0.l + (s1.l - s0.l) * phase);
          s.r = static_cast<int16_t>(s0.r + (s1.r - s0.r) * phase);
          phase += step;
        }
        // Left and right go to the first two speakers, and alternate after that.
        if (ch == 1) s.l = static_cast<int16_t>((s.l + s.r) / 2);
        if (flt) {
          float* o = reinterpret_cast<float*>(data) + i * ch;
          for (int c = 0; c < ch; ++c) o[c] = ((c & 1) ? s.r : s.l) / 32768.0f;
        } else {
          int16_t* o = reinterpret_cast<int16_t*>(data) + i * ch;
          for (int c = 0; c < ch; ++c) o[c] = (c & 1) ? s.r : s.l;
        }
      }
      LeaveCriticalSection(&cs);
      render->ReleaseBuffer(want, 0);
    }
    client->Stop();
  done:
    if (mix) CoTaskMemFree(mix);
    if (render) render->Release();
    if (client) client->Release();
    if (dev) dev->Release();
    if (en) en->Release();
  }
};

WasapiOut g_audio;

const wchar_t* kSliderName[] = {
    L"RF signal", L"RF noise", L"RF ghosting", L"RF tuning",
    L"Chroma bandwidth", L"Colour bleed", L"Sharpness",
    L"Scanlines", L"Bloom", L"Persistence", L"Curvature", L"Mask strength", L"Convergence",
    L"Reflection", L"Glare",
    L"Brightness", L"Contrast", L"Colour"};
constexpr int kSliderN = 18;
constexpr int kKnob0 = 15;  // brightness, contrast, colour: centre detent at 50

float* slider_slot(int i) {
  switch (i) {
    case 0: return &g_video.signal;
    case 1: return &g_video.noise;
    case 2: return &g_video.ghost;
    case 3: return &g_video.tuning;
    case 4: return &g_video.chroma_bw;
    case 5: return &g_video.bleed;
    case 6: return &g_video.sharpness;
    case 7: return &g_video.scanline;
    case 8: return &g_video.bloom;
    case 9: return &g_video.persistence;
    case 10: return &g_video.curvature;
    case 11: return &g_video.mask_strength;
    case 12: return &g_video.convergence;
    case 13: return &g_video.reflection;
    case 14: return &g_video.glare;
    case 15: return &g_video.brightness;
    case 16: return &g_video.contrast;
    default: return &g_video.colour;
  }
}

std::filesystem::path exe_dir();
std::filesystem::path shared_folder() { return exe_dir() / "shared"; }  // PC: on the Amiga

std::filesystem::path exe_dir() {
  static std::filesystem::path dir = []() {
    wchar_t buf[MAX_PATH] = {};
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) return std::filesystem::path(buf).parent_path();
    return std::filesystem::current_path();
  }();
  return dir;
}

std::string ini_path(const char* filename) {
  return (exe_dir() / filename).string();
}

bool composite_video_allowed() {
  // On the A2000 range (A1500 / A2000HD / A2500), colour Composite video requires the Commodore A2031 Video Slot card.
  const bool is_a2k_range = g_cfg.a1500 || g_cfg.a2000 || g_cfg.a2500 != 0;
  if (is_a2k_range) return g_cfg.a2031_video;
  return true;
}

bool rf_video_allowed() {
  // On the A2000 range, RF output requires the Commodore A2031 Video Slot card.
  const bool is_a2k_range = g_cfg.a1500 || g_cfg.a2000 || g_cfg.a2500 != 0;
  if (is_a2k_range) return g_cfg.a2031_video;
  // On the Amiga 500 and Amiga 500+, RF output requires the Commodore A520 TV Modulator.
  const bool is_a500_series = !g_cfg.a1000 && !g_cfg.a1500 && !g_cfg.a2000 && g_cfg.a2500 == 0 &&
                              !g_cfg.a600 && !g_cfg.a1200 && !g_cfg.cd32 && !g_cfg.cdtv &&
                              g_cfg.a3000 == 0 && g_cfg.a4000 == 0 && !g_cfg.walker;
  if (is_a500_series) return g_cfg.a520_modulator;
  return true;
}

void save_video() { a500::save_video_settings(ini_path("a500.ini"), g_video); }

void check_video_menu() {
  const bool comp_ok = composite_video_allowed();
  const bool rf_ok = rf_video_allowed();
  if (g_video.path == a500::VideoPath::Composite && !comp_ok) {
    g_video.path = a500::VideoPath::Rgb;
  }
  if (g_video.path == a500::VideoPath::Rf && !rf_ok) {
    g_video.path = comp_ok ? a500::VideoPath::Rgb : a500::VideoPath::Rgb;
    g_video.noise = 0.0f;
    g_video.ghost = 0.0f;
    g_video.tuning = 0.0f;
  }
  if (!comp_ok) {
    g_video.bleed = 0.0f;
  }
  EnableMenuItem(g_menu, kIdVidComp, MF_BYCOMMAND | (comp_ok ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdVidRf, MF_BYCOMMAND | (rf_ok ? MF_ENABLED : MF_GRAYED));
  int id = kIdVidRgb;
  if (g_video.path == a500::VideoPath::Composite) id = kIdVidComp;
  else if (g_video.path == a500::VideoPath::Rf) id = kIdVidRf;
  CheckMenuRadioItem(g_menu, kIdVidRgb, kIdVidRf, id, MF_BYCOMMAND);
  const UINT pal_chk = MF_BYCOMMAND | (!g_cfg.ntsc ? MF_CHECKED : MF_UNCHECKED);
  const UINT ntsc_chk = MF_BYCOMMAND | (g_cfg.ntsc ? MF_CHECKED : MF_UNCHECKED);
  const UINT bz = MF_BYCOMMAND | (g_video.bezel ? MF_CHECKED : MF_UNCHECKED);
  const int in_mode = std::clamp(g_cfg.display_input_mode, 0, 4);
  const bool pi_on = (g_mac != nullptr && g_mac->pistorm_active());
  const bool pc_on = (g_mac != nullptr && g_mac->pc_bridge_active());
  const UINT in_auto_chk  = MF_BYCOMMAND | (in_mode == 0 ? MF_CHECKED : MF_UNCHECKED);
  const UINT in_amiga_chk = MF_BYCOMMAND | (in_mode == 1 ? MF_CHECKED : MF_UNCHECKED);
  const UINT in_rtg_chk   = MF_BYCOMMAND | (in_mode == 2 ? MF_CHECKED : MF_UNCHECKED);
  const UINT in_rpi_chk   = MF_BYCOMMAND | (in_mode == 3 && pi_on ? MF_CHECKED : MF_UNCHECKED);
  const UINT in_pc_chk    = MF_BYCOMMAND | (in_mode == 4 && pc_on ? MF_CHECKED : MF_UNCHECKED);
  const UINT pi_en        = MF_BYCOMMAND | (pi_on ? MF_ENABLED : MF_GRAYED);
  const UINT pc_en        = MF_BYCOMMAND | (pc_on ? MF_ENABLED : MF_GRAYED);
  for (int i = 0, n = GetMenuItemCount(g_menu); i < n; ++i) {
    if (HMENU sub = GetSubMenu(g_menu, i)) {
      CheckMenuItem(sub, kIdBezel1084, bz);
      CheckMenuItem(sub, kIdVidPal, pal_chk);
      CheckMenuItem(sub, kIdVidNtsc, ntsc_chk);
      CheckMenuItem(sub, kIdVidInputAuto, in_auto_chk);
      CheckMenuItem(sub, kIdVidInputAmiga, in_amiga_chk);
      CheckMenuItem(sub, kIdVidInputRtg, in_rtg_chk);
      CheckMenuItem(sub, kIdVidInputRpi, in_rpi_chk);
      CheckMenuItem(sub, kIdVidInputPcBridge, in_pc_chk);
      EnableMenuItem(sub, kIdVidInputRpi, pi_en);
      EnableMenuItem(sub, kIdVidInputPcBridge, pc_en);
      EnableMenuItem(sub, kIdRpiAttachSd, pi_en);
      EnableMenuItem(sub, kIdRpiEjectSd, pi_en);
      EnableMenuItem(sub, kIdRpiReboot, pi_en);
    }
  }
  CheckMenuItem(g_menu, kIdVidInputAuto, in_auto_chk);
  CheckMenuItem(g_menu, kIdVidInputAmiga, in_amiga_chk);
  CheckMenuItem(g_menu, kIdVidInputRtg, in_rtg_chk);
  CheckMenuItem(g_menu, kIdVidInputRpi, in_rpi_chk);
  CheckMenuItem(g_menu, kIdVidInputPcBridge, in_pc_chk);
  EnableMenuItem(g_menu, kIdVidInputRpi, pi_en);
  EnableMenuItem(g_menu, kIdVidInputPcBridge, pc_en);
  EnableMenuItem(g_menu, kIdRpiAttachSd, pi_en);
  EnableMenuItem(g_menu, kIdRpiEjectSd, pi_en);
  EnableMenuItem(g_menu, kIdRpiReboot, pi_en);
}

std::wstring widen(const std::string& s);

void trigger_video_input_osd() {
  if (!g_mac) return;
  g_video_input_osd_text = widen(g_mac->active_video_output_label());
  g_video_input_osd_until_ms = GetTickCount64() + 3000ULL;
}

void sync_disks_window();

void sync_sliders(HWND wnd) {
  if (!wnd) return;
  const bool comp_ok = composite_video_allowed();
  const bool rf_ok = rf_video_allowed();
  for (int i = 0; i < kSliderN; ++i) {
    HWND tb = GetDlgItem(wnd, kSlider0 + i);
    if (tb) {
      bool en = true;
      if (i >= 0 && i <= 3) en = rf_ok;
      else if (i >= 4 && i <= 5) en = comp_ok;
      EnableWindow(tb, en ? TRUE : FALSE);
      SendMessageW(tb, TBM_SETPOS, TRUE, static_cast<LPARAM>(*slider_slot(i) * 100.f));
    }
  }
  if (HWND bcomp = GetDlgItem(wnd, kPresetComp)) EnableWindow(bcomp, comp_ok ? TRUE : FALSE);
  if (HWND brf = GetDlgItem(wnd, kPresetRf)) EnableWindow(brf, rf_ok ? TRUE : FALSE);
  int mask = g_video.mask == a500::CrtMask::Grille ? 2 : g_video.mask == a500::CrtMask::Slot ? 1 : 0;
  SendDlgItemMessageW(wnd, kMaskCombo, CB_SETCURSEL, mask, 0);
  SendDlgItemMessageW(wnd, kBezelCheck, BM_SETCHECK, g_video.bezel ? BST_CHECKED : BST_UNCHECKED, 0);
}

void apply_slider(HWND wnd, int id) {
  int i = id - kSlider0;
  if (i < 0 || i >= kSliderN) return;
  int pos = static_cast<int>(SendDlgItemMessageW(wnd, id, TBM_GETPOS, 0, 0));
  if (i >= kKnob0 && pos >= 48 && pos <= 52) {
    pos = 50;
    SendDlgItemMessageW(wnd, id, TBM_SETPOS, TRUE, 50);
  }
  *slider_slot(i) = pos / 100.f;
  save_video();
  if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
}

std::wstring widen(const std::string& s) {
  if (s.empty()) return L"";
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
  if (!w.empty() && w.back() == L'\0') w.pop_back();
  return w;
}

std::string narrow(const std::wstring& w) {
  if (w.empty()) return "";
  int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
  std::string s(n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
  if (!s.empty() && s.back() == '\0') s.pop_back();
  return s;
}

std::string open_file(HWND owner, const wchar_t* filter, const std::wstring& folder = L"") {
  wchar_t buf[MAX_PATH] = {};
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner = owner;
  ofn.lpstrFilter = filter;
  ofn.lpstrFile = buf;
  ofn.nMaxFile = MAX_PATH;
  if (!folder.empty()) ofn.lpstrInitialDir = folder.c_str();
  ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  if (!GetOpenFileNameW(&ofn)) return "";
  return narrow(buf);
}

// Starts in this emulator's own folder: the last one used can be that of an older version,
// with another copy of the same disk.
std::string open_hard_disk(HWND owner) {
  return open_file(owner, L"Hard disk (*.hdf;*.hdz;*.img)\0*.hdf;*.hdz;*.img\0All\0*.*\0", (exe_dir() / "media").wstring());
}

struct RomSlot {
  const wchar_t* title;
  std::string* path;
  a500::RomKind kind;
};

RomSlot rom_slots(a500::Config& cfg, int i) {
  static const wchar_t* titles[5] = {L"Kickstart", L"Extended ROM", L"HD8+ boot ROM", L"A530 boot ROM",
                                     L"PC286 BIOS"};
  std::string* paths[5] = {&cfg.kickstart, &cfg.ext_rom, &cfg.boot_rom, &cfg.a530_rom, &cfg.pc_bios};
  a500::RomKind kinds[5] = {a500::RomKind::Kickstart, a500::RomKind::Extended, a500::RomKind::Boot,
                            a500::RomKind::Boot, a500::RomKind::Bios};
  return {titles[i], paths[i], kinds[i]};
}

std::string resolve_asset(const char* primary, const char* fallback = nullptr) {
  namespace fs = std::filesystem;
  const fs::path base = exe_dir();
  const fs::path repo = base / ".." / ".." / "..";
  auto try_one = [&](const char* rel) -> std::string {
    if (!rel || !rel[0]) return "";
    fs::path p(widen(rel));
    if (p.is_absolute()) {
      std::ifstream f(p, std::ios::binary);
      if (f) return narrow(p.wstring());
      return "";
    }
    const fs::path candidates[3] = {base / p, repo / p, p};
    for (const auto& c : candidates) {
      std::ifstream f(c, std::ios::binary);
      if (f) {
        std::error_code ec;
        fs::path wc = fs::weakly_canonical(c, ec);
        return narrow((ec ? c : wc).wstring());
      }
    }
    return "";
  };
  std::string found = try_one(primary);
  if (!found.empty()) return found;
  found = try_one(fallback);
  if (!found.empty()) return found;
  fs::path p(widen(primary));
  return narrow((p.is_absolute() ? p : (base / p)).wstring());
}

// The first of these files that exists; empty when there is none.
std::string first_asset(std::initializer_list<const char*> names) {
  for (const char* name : names) {
    std::string found = resolve_asset(name);
    std::error_code ec;
    if (std::filesystem::is_regular_file(widen(found), ec)) return found;
  }
  return "";
}

// Assigns a disk to one of the four places. The same disk in two places would be
// destroyed, so a disk that has a place already can only move.
bool assign_disk(HWND owner, std::string& place, const std::string& path) {
  const std::pair<std::string*, const wchar_t*> places[] = {
      {&g_cfg.hdf, L"IDE HD0"}, {&g_cfg.hd1, L"IDE HD1"}, {&g_cfg.scsi_hd0, L"SCSI HD0"}, {&g_cfg.scsi_hd1, L"SCSI HD1"}};
  const std::string unpacked = path + ".unpacked.hdf";
  std::error_code ec;
  const auto disk = a500::DiskFile::open(std::filesystem::exists(widen(unpacked), ec) ? unpacked : path, true);
  if ((&place == &g_cfg.hdf || &place == &g_cfg.hd1) && g_cfg.aaa && disk && disk->size() > (4ull << 30) &&
      MessageBoxW(owner,
                  L"This disk is larger than 4 GB. On IDE the Amiga cannot use the part beyond 4 GB, and "
                  L"partitions there stay hidden. SCSI has no such limit.\n\nAttach it to IDE anyway?",
                  L"Hard disks", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
    return false;
  }
  for (const auto& [other, name] : places) {
    if (other == &place || !a500::same_disk(*other, path)) continue;
    const std::wstring text = L"This disk is already attached as " + std::wstring(name) +
                              L".\n\nMove it here? The Amiga restarts.";
    if (MessageBoxW(owner, text.c_str(), L"Hard disks", MB_YESNO | MB_ICONQUESTION) != IDYES) return false;
    other->clear();
  }
  place = path;
  return true;
}

bool disk_in_use(const std::string& path) {
  for (const auto* place : {&g_cfg.hdf, &g_cfg.hd1, &g_cfg.scsi_hd0, &g_cfg.scsi_hd1}) {
    if (a500::same_disk(*place, path)) return true;
  }
  return false;
}

// A disk that AmigaOS cannot start from, usually damaged by an earlier version, would only
// show a requester. Offer a fresh one from its .hdz, or to leave the disk out.
void offer_disk_repair(std::string& place) {
  constexpr std::string_view kWork = ".unpacked.hdf";
  std::error_code ec;
  std::string source = place;
  if (a500::is_unpacked_hd_image(source) && std::filesystem::exists(widen(source.substr(0, source.size() - kWork.size())), ec)) {
    source.resize(source.size() - kWork.size());
  }
  const std::string disk = a500::current_hd_image(source);
  const std::string damage = disk.empty() ? std::string() : a500::boot_volume_damage(disk);
  if (damage.empty()) return;
  const auto name = [](const std::string& path) { return std::filesystem::path(widen(path)).filename().wstring(); };
  std::wstring text = L"The hard disk " + name(disk) + L" is damaged, and the Amiga cannot start from it (" + widen(damage) + L").\n\n";
  if (disk == source) {
    text += L"Start without it? The file is not changed.";
    if (MessageBoxW(nullptr, text.c_str(), L"Hard disks", MB_YESNO | MB_ICONWARNING) == IDYES) place.clear();
    return;
  }
  text += L"Make a fresh one from " + name(source) + L"? The damaged disk is kept under another name, with the files you saved on it.";
  if (MessageBoxW(nullptr, text.c_str(), L"Hard disks", MB_YESNO | MB_ICONWARNING) != IDYES) return;
  if (a500::set_aside_hd_image(source).empty()) {
    MessageBoxW(nullptr, L"The damaged disk could not be renamed. Another program may be using it.", L"Hard disks", MB_OK | MB_ICONWARNING);
    return;
  }
  place = source;
}

void save_roms();

// The Kickstart 3.1 of the A4000T has no workbench.library. With disks for the A4000, the
// Workbench screen then opens but stays empty.
void check_kickstart_has_workbench(HWND owner, bool may_switch) {
  if (!g_cfg.aaa || g_cfg.a4000 == 0) return;
  const auto missing = [](const std::string& path) {
    std::ifstream in(std::filesystem::path(widen(path)), std::ios::binary);
    return a500::kickstart_lacks_workbench({std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()});
  };
  if (!missing(g_cfg.kickstart)) return;
  for (const auto& disk : {g_cfg.hdf, g_cfg.scsi_hd0}) {
    const std::string file = disk.empty() ? std::string() : a500::current_hd_image(disk);
    if (!file.empty() && a500::disk_has_workbench_library(file)) return;
  }
  const auto name = [](const std::string& path) { return std::filesystem::path(widen(path)).filename().wstring(); };
  std::wstring text = L"The Kickstart " + name(g_cfg.kickstart) +
                      L" is the one of the A4000T. It does not contain the Workbench, so the Workbench screen would stay empty.\n\n";
  const auto folder = [](const char* sub) {
    const auto s = (exe_dir() / sub).u8string();
    return std::string(s.begin(), s.end());
  };
  const std::string other = may_switch ? a500::find_kickstart_with_workbench({folder("roms"), folder("media")}) : std::string();
  if (!other.empty()) {
    text += L"The emulator now uses " + name(other) + L" instead.";
    g_cfg.kickstart = other;
    save_roms();
  } else {
    text += L"Use the Kickstart 3.1 of the A4000 (version 40.68): copy it into the roms folder as kick31_a4000.rom.";
  }
  MessageBoxW(owner, text.c_str(), L"Kickstart", MB_OK | (other.empty() ? MB_ICONWARNING : MB_ICONINFORMATION));
}

std::string find_workbench_disk() {
  return first_asset({"media/aaa_wb31_100gb.hdz", "aaa_wb31_100gb.hdz", "media/aaa_wb31_100gb.hdf", "aaa_wb31_100gb.hdf"});
}

std::string resolve_if_relative(const std::string& p) {
  if (p.empty()) return "";
  namespace fs = std::filesystem;
  fs::path fp(widen(p));
  std::error_code ec;
  if (fp.is_absolute() && !fs::exists(fp, ec)) {
    std::string norm = p;
    std::replace(norm.begin(), norm.end(), '\\', '/');
    for (const char* marker : {"/roms/", "/disks/"}) {
      auto pos = norm.rfind(marker);
      if (pos != std::string::npos) {
        std::string rel = norm.substr(pos + 1);
        std::string found = resolve_asset(rel.c_str());
        if (!found.empty() && fs::exists(widen(found), ec)) return found;
      }
    }
    std::string fname = narrow(fp.filename().wstring());
    if (!fname.empty()) {
      std::string found = resolve_asset(fname.c_str());
      if (!found.empty() && fs::exists(widen(found), ec)) return found;
    }
  }
  return resolve_asset(p.c_str());
}

const wchar_t* machine_title(const a500::Config& cfg) {
  if (cfg.sam460 == 2) return L"ACube Sam460cr (PPC 460EX, 2 GB DDR2, Envy24HT PCIe x1, U-Boot)";
  if (cfg.sam460 == 1) return L"AmigaOne 500 (ACube Sam460ex, PPC 460EX, 2 GB DDR2, U-Boot)";
  if (cfg.pegasos2 == 2) return L"Pegasos II G4 (MPC7447 1 GHz, MV64361 + VT8231, Radeon 9250 AGP)";
  if (cfg.pegasos2 == 1) return L"Pegasos II G3 (IBM 750CXe 600 MHz, MV64361 + VT8231, Radeon 9200 AGP)";
  if (cfg.walker) return L"Amiga Walker [PROTOTYPE]";
  if (cfg.a1000) return L"Amiga 1000";
  if (cfg.a1500) return L"Amiga 1500 UK";
  if (cfg.a2000) return L"Amiga 2000HD";
  if (cfg.a2500 == 1) return (cfg.a2500_cpu == 1) ? L"Amiga 2500A/30" : L"Amiga 2500A/20";
  if (cfg.a2500 == 2) return (cfg.a2500_cpu == 1) ? L"Amiga 2500B/30" : L"Amiga 2500B/20";
  if (cfg.a2500 == 3) return L"Amiga 2500UX";
  if (cfg.a3000 == 1) return L"Amiga 3000";
  if (cfg.a3000 == 2) return L"Amiga 3000T";
  if (cfg.a3000 == 3) return L"Amiga 3000T+40";
  if (cfg.a3000 == 4) return L"Amiga 3000UX";
  if (cfg.a3000 == 5) return L"Amiga 3500 Tower";
  if (cfg.a4000 == 1) return L"Amiga 4000/030";
  if (cfg.aaa) return L"GrokToys Ai-AAA A4000 (AAA/Nyx)";
  if (cfg.a4000 == 2) return L"Amiga 4000/040";
  if (cfg.a4000 == 3) return L"Amiga 4000T";
  if (cfg.cdtv) return L"Amiga CDTV";
  if (cfg.cd32) return L"Amiga CD32";
  if (cfg.a1200) {
    if (a500::MiscProcCard::is_pistorm_card(cfg.misc_proc_card) && (!cfg.hdf.empty() || !cfg.hd1.empty())) {
      return L"Amiga 1200HD + PiStorm32-Lite (WB 3.1 + Emu68 v1.1)";
    }
    if ((cfg.a1200_accel == 1 || cfg.rtg_card == static_cast<int>(a500::RtgCardId::ApolloVampireV4Saga)) &&
        (!cfg.hdf.empty() || !cfg.hd1.empty())) {
      return L"Amiga 1200HD + Apollo Vampire 1200 V2 (68080 CoffinOS R65)";
    }
    return (cfg.hdf.empty() && cfg.hd1.empty()) ? L"Amiga 1200" : L"Amiga 1200HD";
  }
  if (cfg.a600) {
    return (cfg.hdf.empty() && cfg.hd1.empty()) ? L"Amiga 600" : L"Amiga 600HD";
  }
  if (cfg.side == 3) return cfg.a500_plus ? L"Amiga 500 Plus + A570" : L"Amiga 500 + A570";
  if (cfg.side == 1) return L"Amiga 500 + GVP A530";
  if (cfg.side == 0) return L"Amiga 500 + GVP HD8+";
  if (cfg.a500_plus) return L"Amiga 500 Plus";
  return L"Amiga 500";
}

void update_window_title() {
  if (!g_hwnd) return;
  std::wstring title = machine_title(g_cfg);
  if (g_mouse_captured) {
    title += L" \u2014 Mouse captured (Shift+Ctrl to release)";
  }
  SetWindowTextW(g_hwnd, title.c_str());
}

struct DisplayGeom {
  int view_w = 1;
  int view_h = 1;
  int dst_x = 0;
  int dst_y = 0;
  int dst_w = 1;
  int dst_h = 1;
  a500::BezelLayout bezel{};
  RECT screen_client{};
};

DisplayGeom compute_display_geom(int client_w, int client_h) {
  DisplayGeom g;
  const int bar = g_status_bar ? 34 : 0;
  g.view_w = std::max(1, client_w);
  g.view_h = std::max(1, client_h - bar);
  if (g_video.bezel) {
    g.bezel = a500::compute_bezel_layout(g.view_w, g.view_h);
    g.dst_w = g.bezel.outer_w;
    g.dst_h = g.bezel.outer_h;
    g.dst_x = (g.view_w - g.dst_w) / 2;
    g.dst_y = (g.view_h - g.dst_h) / 2;
    g.screen_client = {
        g.dst_x + g.bezel.screen_x,
        g.dst_y + g.bezel.screen_y,
        g.dst_x + g.bezel.screen_x + g.bezel.screen_w,
        g.dst_y + g.bezel.screen_y + g.bezel.screen_h,
    };
  } else {
    g.dst_w = g.view_w;
    g.dst_h = (g.view_w * 3 + 2) / 4;
    if (g.dst_h > g.view_h) {
      g.dst_h = g.view_h;
      g.dst_w = (g.view_h * 4 + 1) / 3;
    }
    g.dst_w = std::max(1, g.dst_w);
    g.dst_h = std::max(1, g.dst_h);
    g.dst_x = (g.view_w - g.dst_w) / 2;
    g.dst_y = (g.view_h - g.dst_h) / 2;
    g.screen_client = {g.dst_x, g.dst_y, g.dst_x + g.dst_w, g.dst_y + g.dst_h};
  }
  return g;
}

bool bezel_hit(const a500::BezelRect& r, int x, int y) {
  return r.w > 0 && r.h > 0 && x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

bool compute_capture_screen_rect(HWND hwnd, RECT& out_rc) {
  if (!hwnd || IsIconic(hwnd) || !IsWindowVisible(hwnd)) return false;
  RECT cr{};
  if (!GetClientRect(hwnd, &cr)) return false;
  DisplayGeom g = compute_display_geom(cr.right, cr.bottom);
  const int sw = g.screen_client.right - g.screen_client.left;
  const int sh = g.screen_client.bottom - g.screen_client.top;
  if (sw < 8 || sh < 8) return false;
  POINT tl{g.screen_client.left + 2, g.screen_client.top + 2};
  POINT br{g.screen_client.right - 2, g.screen_client.bottom - 2};
  ClientToScreen(hwnd, &tl);
  ClientToScreen(hwnd, &br);
  RECT sr{tl.x, tl.y, br.x, br.y};
  HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi{sizeof(mi)};
  if (mon && GetMonitorInfoW(mon, &mi)) {
    RECT clipped{};
    if (!IntersectRect(&clipped, &sr, &mi.rcMonitor)) return false;
    sr = clipped;
  }
  if (sr.right - sr.left < 4 || sr.bottom - sr.top < 4) return false;
  out_rc = sr;
  return true;
}

ULONGLONG g_last_recenter_ms = 0;

void recenter_captured_cursor(HWND hwnd) {
  RECT sr{};
  if (!compute_capture_screen_rect(hwnd, sr)) return;
  int sx = (sr.left + sr.right) / 2;
  int sy = (sr.top + sr.bottom) / 2;
  g_last_recenter_ms = GetTickCount64();
  SetCursorPos(sx, sy);
  POINT actual{sx, sy};
  GetCursorPos(&actual);
  ScreenToClient(hwnd, &actual);
  g_capture_cx = actual.x;
  g_capture_cy = actual.y;
}

void capture_mouse(HWND hwnd) {
  if (g_mouse_captured || !hwnd) return;
  RECT sr{};
  if (!compute_capture_screen_rect(hwnd, sr)) return;
  SetFocus(hwnd);
  if (!ClipCursor(&sr)) return;
  g_mouse_captured = true;
  g_swallow_capture_click = true;
  g_mouse_dx = 0;
  g_mouse_dy = 0;
  recenter_captured_cursor(hwnd);
  SetCursor(nullptr);
  update_window_title();
  InvalidateRect(hwnd, nullptr, FALSE);
}

void release_mouse() {
  bool was_captured = g_mouse_captured;
  g_mouse_captured = false;
  g_swallow_capture_click = false;
  g_mouse_dx = 0;
  g_mouse_dy = 0;
  ClipCursor(nullptr);
  if (was_captured) {
    SetCursor(LoadCursor(nullptr, IDC_ARROW));
  }
  if (g_mac) {
    for (int k = 0; k < 128; ++k) {
      if (g_key_down[k]) {
        g_key_down[k] = false;
        if (k != 0x62) g_mac->queue_key(static_cast<uint8_t>(k | 0x80));
      }
    }
    g_mac->set_mouse_buttons(false, false);
    g_mac->set_port_digital(0, 0, 0, false);
    g_mac->set_port_digital(1, 0, 0, false);
  }
  update_window_title();
  if (g_hwnd && was_captured) {
    InvalidateRect(g_hwnd, nullptr, FALSE);
  }
}

void flush_mouse_delta() {
  if (!g_mac || (g_mouse_dx == 0 && g_mouse_dy == 0)) return;
  int sx = std::clamp(g_mouse_dx, -120, 120);
  int sy = std::clamp(g_mouse_dy, -120, 120);
  g_mouse_dx -= sx;
  g_mouse_dy -= sy;
  g_mac->mouse_move(sx, sy);
}

int current_model_id();

std::string model_ini_path(int model_id) {
  char fn[64];
  snprintf(fn, sizeof(fn), "a500-model-%d.ini", model_id);
  return ini_path(fn);
}

void write_cfg_to_stream(std::ostream& o, int model_id) {
  o << "active_model_id=" << model_id << "\n";
  const char* keys[5] = {"kickstart", "ext", "boot", "a530", "bios"};
  for (int i = 0; i < 5; ++i) o << keys[i] << "=" << *rom_slots(g_cfg, i).path << "\n";
  o << "a1000=" << (g_cfg.a1000 ? 1 : 0) << "\n";
  o << "a1500=" << (g_cfg.a1500 ? 1 : 0) << "\n";
  o << "a2000=" << (g_cfg.a2000 ? 1 : 0) << "\n";
  o << "a2500=" << g_cfg.a2500 << "\n";
  o << "a2500_cpu=" << g_cfg.a2500_cpu << "\n";
  o << "a500_plus=" << (g_cfg.a500_plus ? 1 : 0) << "\n";
  o << "a600=" << (g_cfg.a600 ? 1 : 0) << "\n";
  o << "a1200=" << (g_cfg.a1200 ? 1 : 0) << "\n";
  o << "side=" << g_cfg.side << "\n";
  o << "slow_ram=" << (g_cfg.slow_ram ? 1 : 0) << "\n";
  o << "gvp_ram_mb=" << g_cfg.gvp_ram_mb << "\n";
  o << "a530_ram_mb=" << g_cfg.a530_ram_mb << "\n";
  o << "ec030_mhz=" << g_cfg.ec030_mhz << "\n";
  o << "fpu=" << (g_cfg.fpu ? 1 : 0) << "\n";
  o << "fpu_mhz=" << g_cfg.fpu_mhz << "\n";
  o << "pc286=" << (g_cfg.pc286 ? 1 : 0) << "\n";
  o << "turbo_floppy=" << (g_cfg.turbo_floppy ? 1 : 0) << "\n";
  o << "turbo_hd=" << (g_cfg.turbo_hd ? 1 : 0) << "\n";
  o << "drives=" << g_cfg.drives << "\n";
  auto keep_existing_df = [](const std::string& p) -> std::string {
    if (p.empty()) return std::string();
    if (p.find("_lha_drive.adf") != std::string::npos) {
      std::error_code ec;
      if (!std::filesystem::exists(widen(p), ec)) return std::string();
    }
    return p;
  };
  o << "df0=" << keep_existing_df(g_cfg.df0) << "\n";
  o << "df1=" << keep_existing_df(g_cfg.df1) << "\n";
  o << "df2=" << keep_existing_df(g_cfg.df2) << "\n";
  o << "df3=" << keep_existing_df(g_cfg.df3) << "\n";
  o << "df0_enabled=" << (g_cfg.df0_enabled ? 1 : 0) << "\n";
  o << "df1_enabled=" << (g_cfg.df1_enabled ? 1 : 0) << "\n";
  o << "df0_protect=" << (g_cfg.df0_protect ? 1 : 0) << "\n";
  o << "df1_protect=" << (g_cfg.df1_protect ? 1 : 0) << "\n";
  o << "df2_protect=" << (g_cfg.df2_protect ? 1 : 0) << "\n";
  o << "df3_protect=" << (g_cfg.df3_protect ? 1 : 0) << "\n";
  o << "hdf=" << g_cfg.hdf << "\n";
  o << "hd1=" << g_cfg.hd1 << "\n";
  o << "hd2=" << g_cfg.hd2 << "\n";
  o << "hd3=" << g_cfg.hd3 << "\n";
  o << "hd0_ro=" << (g_cfg.hd0_ro ? 1 : 0) << "\n";
  o << "hd1_ro=" << (g_cfg.hd1_ro ? 1 : 0) << "\n";
  o << "hd2_ro=" << (g_cfg.hd2_ro ? 1 : 0) << "\n";
  o << "hd3_ro=" << (g_cfg.hd3_ro ? 1 : 0) << "\n";
  o << "cdrom=" << g_cfg.cdrom << "\n";
  o << "cdrom_enabled=" << (g_cfg.cdrom_enabled ? 1 : 0) << "\n";
  o << "a1000_a1050=" << (g_cfg.a1000_a1050 ? 1 : 0) << "\n";
  o << "a1000_fast_card=" << g_cfg.a1000_fast_card << "\n";
  o << "a1000_fast_kb=" << g_cfg.a1000_fast_kb << "\n";
  o << "a500_trapdoor=" << g_cfg.a500_trapdoor << "\n";
  o << "a500_fast_card=" << g_cfg.a500_fast_card << "\n";
  o << "exp8000_ram_mb=" << g_cfg.exp8000_ram_mb << "\n";
  o << "exp8000_68010=" << (g_cfg.exp8000_68010 ? 1 : 0) << "\n";
  o << "exp8000_fpu_mhz=" << g_cfg.exp8000_fpu_mhz << "\n";
  o << "a601_kb=" << g_cfg.a601_kb << "\n";
  o << "zorro2_ram_card=" << g_cfg.zorro2_ram_card << "\n";
  o << "zorro2_ram_mb=" << g_cfg.zorro2_ram_mb << "\n";
  o << "a2232=" << (g_cfg.a2232 ? 1 : 0) << "\n";
  o << "a2232_out_file=" << g_cfg.a2232_out_file << "\n";
  o << "a2232_in_file=" << g_cfg.a2232_in_file << "\n";
  o << "a600_accel=" << g_cfg.a600_accel << "\n";
  o << "a620_ram_mb=" << g_cfg.a620_ram_mb << "\n";
  o << "a630_ram_mb=" << g_cfg.a630_ram_mb << "\n";
  o << "a630_mhz=" << g_cfg.a630_mhz << "\n";
  o << "a1200_accel=" << g_cfg.a1200_accel << "\n";
  o << "a1200_vampire_ram_mb=" << g_cfg.a1200_vampire_ram_mb << "\n";
  o << "mmu_maprom=" << (g_cfg.mmu_maprom ? 1 : 0) << "\n";
  o << "pcmcia_type=" << g_cfg.pcmcia_type << "\n";
  o << "pcmcia_size_mb=" << g_cfg.pcmcia_size_mb << "\n";
  o << "pcmcia_flash=" << g_cfg.pcmcia_flash << "\n";
  o << "cdtv=" << (g_cfg.cdtv ? 1 : 0) << "\n";
  o << "cdtv_fmv=" << (g_cfg.cdtv_fmv ? 1 : 0) << "\n";
  o << "cdtv_sram=" << g_cfg.cdtv_sram << "\n";
  o << "cd32=" << (g_cfg.cd32 ? 1 : 0) << "\n";
  o << "cd32_ext_floppy=" << (g_cfg.cd32_ext_floppy ? 1 : 0) << "\n";
  o << "cd32_nvram=" << g_cfg.cd32_nvram << "\n";
  o << "a570_ram_2mb=" << (g_cfg.a570_ram_2mb ? 1 : 0) << "\n";
  o << "a3000=" << g_cfg.a3000 << "\n";
  o << "a3000_mhz=" << g_cfg.a3000_mhz << "\n";
  o << "a3000_chip_mb=" << g_cfg.a3000_chip_mb << "\n";
  o << "a3000_ram_mb=" << g_cfg.a3000_ram_mb << "\n";
  o << "a3000_accel=" << g_cfg.a3000_accel << "\n";
  o << "a3000_accel_mhz=" << g_cfg.a3000_accel_mhz << "\n";
  o << "a3000_accel_ram_mb=" << g_cfg.a3000_accel_ram_mb << "\n";
  o << "a4000=" << g_cfg.a4000 << "\n";
  o << "a4000_ram_mb=" << g_cfg.a4000_ram_mb << "\n";
  o << "aaa=" << (g_cfg.aaa ? 1 : 0) << "\n";
  o << "cpu64=" << (g_cfg.cpu64 ? 1 : 0) << "\n";
  o << "work_disk_off=" << (g_cfg.no_work_disk ? 1 : 0) << "\n";
  o << "all_menus=" << (g_all_menus ? 1 : 0) << "\n";
  o << "aaa_modes_patch=" << (g_cfg.aaa_modes_patch ? 1 : 0) << "\n";
  o << "a4000_accel=" << g_cfg.a4000_accel << "\n";
  o << "a4000_accel_mhz=" << g_cfg.a4000_accel_mhz << "\n";
  o << "a4000_accel_ram_mb=" << g_cfg.a4000_accel_ram_mb << "\n";
  o << "walker=" << (g_cfg.walker ? 1 : 0) << "\n";
  o << "walker_cpu_mhz=" << g_cfg.walker_cpu_mhz << "\n";
  o << "walker_ram_mb=" << g_cfg.walker_ram_mb << "\n";
  o << "walker_fpu=" << (g_cfg.walker_fpu ? 1 : 0) << "\n";
  o << "cstorm_68k_type=" << g_cfg.cstorm_68k_type << "\n";
  o << "ppc_mhz=" << g_cfg.ppc_mhz << "\n";
  o << "cybervision_ppc=" << (g_cfg.cybervision_ppc ? 1 : 0) << "\n";
  o << "accel_scsi_enabled=" << (g_cfg.accel_scsi_enabled ? 1 : 0) << "\n";
  o << "scsi_hd0=" << g_cfg.scsi_hd0 << "\n";
  o << "scsi_hd1=" << g_cfg.scsi_hd1 << "\n";
  o << "z3_ram_mb=" << g_cfg.z3_ram_mb << "\n";
  o << "amber=" << (g_cfg.amber ? 1 : 0) << "\n";
  o << "hd_floppy=" << (g_cfg.hd_floppy ? 1 : 0) << "\n";
  o << "tiga=" << (g_cfg.tiga ? 1 : 0) << "\n";
  o << "tape_path=" << g_cfg.tape_path << "\n";
  o << "a2090=" << (g_cfg.a2090 ? 1 : 0) << "\n";
  o << "commodore_scsi_ctrl=" << g_cfg.commodore_scsi_ctrl << "\n";
  o << "a2091_ram_kb=" << g_cfg.a2091_ram_kb << "\n";
  o << "a570_scsi=" << (g_cfg.a570_scsi ? 1 : 0) << "\n";
  o << "cdtv_scsi=" << (g_cfg.cdtv_scsi ? 1 : 0) << "\n";
  o << "a2031_video=" << (g_cfg.a2031_video ? 1 : 0) << "\n";
  o << "a520_modulator=" << (g_cfg.a520_modulator ? 1 : 0) << "\n";
  o << "cd32_fmv=" << (g_cfg.cd32_fmv ? 1 : 0) << "\n";
  o << "blizzppc_68k_type=" << g_cfg.blizzppc_68k_type << "\n";
  o << "blizzppc_68k_mhz=" << g_cfg.blizzppc_68k_mhz << "\n";
  o << "blizzppc_ppc_mhz=" << g_cfg.blizzppc_ppc_mhz << "\n";
  o << "a2630=" << (g_cfg.a2630 ? 1 : 0) << "\n";
  o << "mo_path=" << g_cfg.mo_path << "\n";
  o << "cpu_mhz=" << g_cfg.cpu_mhz << "\n";
  o << "ntsc=" << (g_cfg.ntsc ? 1 : 0) << "\n";
  o << "cpu_override=" << g_cfg.cpu_override << "\n";
  o << "fpu_override=" << g_cfg.fpu_override << "\n";
  o << "mmu_override=" << g_cfg.mmu_override << "\n";
  o << "a500_a562_rtc=" << (g_cfg.a500_a562_rtc ? 1 : 0) << "\n";
  o << "rtg_card=" << g_cfg.rtg_card << "\n";
  o << "rtg_vram_mb=" << g_cfg.rtg_vram_mb << "\n";
  o << "display_input_mode=" << g_cfg.display_input_mode << "\n";
  if (!g_cfg.pistorm_sd_path.empty()) o << "pistorm_sd_path=" << g_cfg.pistorm_sd_path << "\n";
  o << "net_card=" << g_cfg.net_card << "\n";
  o << "bsdsocket=" << (g_cfg.bsdsocket ? 1 : 0) << "\n";
  if (g_cfg.pegasos2 != 0) {
    o << "pegasos2=" << g_cfg.pegasos2 << "\n";
    o << "pegasos2_ram_mb=" << g_cfg.pegasos2_ram_mb << "\n";
    o << "pegasos2_radeon9250=" << (g_cfg.pegasos2_radeon9250 ? 1 : 0) << "\n";
    if (!g_cfg.pegasos2_rom.empty()) o << "pegasos2_rom=" << g_cfg.pegasos2_rom << "\n";
    if (!g_cfg.pegasos2_serial_out.empty()) o << "pegasos2_serial_out=" << g_cfg.pegasos2_serial_out << "\n";
    if (!g_cfg.pegasos2_serial_in.empty()) o << "pegasos2_serial_in=" << g_cfg.pegasos2_serial_in << "\n";
  }
  if (g_cfg.sam460 != 0) {
    o << "sam460=" << g_cfg.sam460 << "\n";
    o << "sam460_cpu_mhz=" << g_cfg.sam460_cpu_mhz << "\n";
    o << "sam460_gfx=" << g_cfg.sam460_gfx << "\n";
    o << "sam460_envy24ht=" << (g_cfg.sam460_envy24ht ? 1 : 0) << "\n";
    o << "sam460_sata_card=" << g_cfg.sam460_sata_card << "\n";
    if (!g_cfg.sam460_uboot_rom.empty()) o << "sam460_uboot_rom=" << g_cfg.sam460_uboot_rom << "\n";
    if (!g_cfg.sam460_hd_folder.empty()) o << "sam460_hd_folder=" << g_cfg.sam460_hd_folder << "\n";
    if (!g_cfg.sam460_serial_out.empty()) o << "sam460_serial_out=" << g_cfg.sam460_serial_out << "\n";
    if (!g_cfg.sam460_serial_in.empty()) o << "sam460_serial_in=" << g_cfg.sam460_serial_in << "\n";
  }
  o << "net_a2065_emu=" << (g_cfg.net_a2065_emu ? 1 : 0) << "\n";
  o << "net_a560_ram_kb=" << g_cfg.net_a560_ram_kb << "\n";
  o << "net_qnet1200_ram_mb=" << g_cfg.net_qnet1200_ram_mb << "\n";
  o << "net_qnet1200_fpu=" << (g_cfg.net_qnet1200_fpu ? 1 : 0) << "\n";
  o << "scsi_card=" << g_cfg.scsi_card << "\n";
  o << "scsi_card_ram_mb=" << g_cfg.scsi_card_ram_mb << "\n";
  o << "ram_card=" << g_cfg.ram_card << "\n";
  o << "ram_card_kb=" << g_cfg.ram_card_kb << "\n";
  o << "ram_card_pcmcia_ok=" << (g_cfg.ram_card_pcmcia_ok ? 1 : 0) << "\n";
  o << "ram_card_fpu=" << (g_cfg.ram_card_fpu ? 1 : 0) << "\n";
  o << "ram_card_fpu_mhz=" << g_cfg.ram_card_fpu_mhz << "\n";
  o << "audio_card=" << g_cfg.audio_card << "\n";
  o << "audio_sampler_source=" << g_cfg.audio_sampler_source << "\n";
  o << "audio_gain_pct=" << g_cfg.audio_gain_pct << "\n";
  o << "micronik_z3i=" << (g_cfg.micronik_z3i ? 1 : 0) << "\n";
  o << "micronik_z3i_ram_mb=" << g_cfg.micronik_z3i_ram_mb << "\n";
  o << "micronik_z3i_scsi=" << (g_cfg.micronik_z3i_scsi ? 1 : 0) << "\n";
  o << "misc_proc_card=" << g_cfg.misc_proc_card << "\n";
  o << "misc_proc_mhz=" << g_cfg.misc_proc_mhz << "\n";
  o << "misc_proc_ram_mb=" << g_cfg.misc_proc_ram_mb << "\n";
  o << "misc_proc_fpu=" << (g_cfg.misc_proc_fpu ? 1 : 0) << "\n";
  o << "usb_io_card=" << g_cfg.usb_io_card << "\n";
  o << "usb_storage_path=" << g_cfg.usb_storage_path << "\n";
  o << "bridge_card=" << g_cfg.bridge_card << "\n";
  o << "pc_hd_path=" << g_cfg.pc_hd_path << "\n";
  o << "pc_host_folder=" << g_cfg.pc_host_folder << "\n";
  o << "pc_share_cdrom=" << (g_cfg.pc_share_cdrom ? 1 : 0) << "\n";
  o << "amiga_host_folder=" << g_cfg.amiga_host_folder << "\n";
  o << "misc_expansion_card=" << g_cfg.misc_expansion_card << "\n";
  o << "system_board_card=" << g_cfg.system_board_card << "\n";
  o << "system_board_rom=" << g_cfg.system_board_rom << "\n";
  o << "busboard_card=" << g_cfg.busboard_card << "\n";
  o << "pci_gpu_card=" << g_cfg.pci_gpu_card << "\n";
  o << "pci_sound_card=" << g_cfg.pci_sound_card << "\n";
  o << "pci_net_card=" << g_cfg.pci_net_card << "\n";
  o << "pci_usb_card=" << g_cfg.pci_usb_card << "\n";
  o << "secondary_exp_flags=" << g_cfg.secondary_exp_flags << "\n";
  o << "agnus_model=" << g_cfg.agnus_model << "\n";
  o << "denise_model=" << g_cfg.denise_model << "\n";
  o << "paula_model=" << g_cfg.paula_model << "\n";
  o << "gary_model=" << g_cfg.gary_model << "\n";
  o << "ramsey_model=" << g_cfg.ramsey_model << "\n";
  o << "dmac_model=" << g_cfg.dmac_model << "\n";
  o << "buster_model=" << g_cfg.buster_model << "\n";
  o << "scsi_hd0_ro=" << (g_cfg.scsi_hd0_ro ? 1 : 0) << "\n";
  o << "scsi_hd1_ro=" << (g_cfg.scsi_hd1_ro ? 1 : 0) << "\n";
  o << "mo_ro=" << (g_cfg.mo_ro ? 1 : 0) << "\n";
  o << "a3000_apollo_scsi=" << (g_cfg.a3000_apollo_scsi ? 1 : 0) << "\n";
  o << "port0=" << g_cfg.port0 << "\n";
  o << "port1=" << g_cfg.port1 << "\n";
  o << "printer=" << (g_cfg.printer ? 1 : 0) << "\n";
  o << "printer_model=" << g_cfg.printer_model << "\n";
  o << "printer_idle_ms=" << g_cfg.printer_idle_ms << "\n";
  o << "printer_dir=" << g_cfg.printer_dir << "\n";
  o << "ghostscript=" << g_cfg.ghostscript << "\n";
  o << "status_bar=" << (g_status_bar ? 1 : 0) << "\n";
}

void read_cfg_from_stream(std::istream& in) {
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    auto eq = line.find('=');
    if (eq == std::string::npos) continue;
    std::string k = line.substr(0, eq);
    std::string v = line.substr(eq + 1);
    if (k == "active_model_id") g_active_model_id = std::stoi(v);
    else if (k == "kickstart") g_cfg.kickstart = resolve_if_relative(v);
    else if (k == "ext") g_cfg.ext_rom = resolve_if_relative(v);
    else if (k == "boot") g_cfg.boot_rom = resolve_if_relative(v);
    else if (k == "a530") g_cfg.a530_rom = resolve_if_relative(v);
    else if (k == "bios") g_cfg.pc_bios = resolve_if_relative(v);
    else if (k == "a1000") g_cfg.a1000 = (v == "1");
    else if (k == "a1500") g_cfg.a1500 = (v == "1");
    else if (k == "a2000") g_cfg.a2000 = (v == "1");
    else if (k == "a2500") g_cfg.a2500 = std::stoi(v);
    else if (k == "a2500_cpu") g_cfg.a2500_cpu = std::stoi(v);
    else if (k == "a500_plus") g_cfg.a500_plus = (v == "1");
    else if (k == "a600") g_cfg.a600 = (v == "1");
    else if (k == "a1200") g_cfg.a1200 = (v == "1");
    else if (k == "side") g_cfg.side = std::stoi(v);
    else if (k == "slow_ram") g_cfg.slow_ram = (v == "1");
    else if (k == "gvp_ram_mb") g_cfg.gvp_ram_mb = std::stoi(v);
    else if (k == "a530_ram_mb") g_cfg.a530_ram_mb = std::stoi(v);
    else if (k == "ec030_mhz") g_cfg.ec030_mhz = std::stoi(v);
    else if (k == "fpu") g_cfg.fpu = (v == "1");
    else if (k == "fpu_mhz") g_cfg.fpu_mhz = std::stoi(v);
    else if (k == "pc286") g_cfg.pc286 = (v == "1");
    else if (k == "turbo_floppy") g_cfg.turbo_floppy = (v == "1");
    else if (k == "turbo_hd") g_cfg.turbo_hd = (v == "1");
    else if (k == "drives") g_cfg.drives = std::stoi(v);
    else if (k == "df0") g_cfg.df0 = resolve_if_relative(v);
    else if (k == "df1") g_cfg.df1 = resolve_if_relative(v);
    else if (k == "df2") g_cfg.df2 = resolve_if_relative(v);
    else if (k == "df3") g_cfg.df3 = resolve_if_relative(v);
    else if (k == "df0_enabled") g_cfg.df0_enabled = (v == "1");
    else if (k == "df1_enabled") g_cfg.df1_enabled = (v == "1");
    else if (k == "df0_protect") g_cfg.df0_protect = (v == "1");
    else if (k == "df1_protect") g_cfg.df1_protect = (v == "1");
    else if (k == "df2_protect") g_cfg.df2_protect = (v == "1");
    else if (k == "df3_protect") g_cfg.df3_protect = (v == "1");
    else if (k == "hdf") g_cfg.hdf = resolve_if_relative(v);
    else if (k == "hd1") g_cfg.hd1 = resolve_if_relative(v);
    else if (k == "hd2") g_cfg.hd2 = resolve_if_relative(v);
    else if (k == "hd3") g_cfg.hd3 = resolve_if_relative(v);
    else if (k == "hd0_ro") g_cfg.hd0_ro = (v == "1");
    else if (k == "hd1_ro") g_cfg.hd1_ro = (v == "1");
    else if (k == "hd2_ro") g_cfg.hd2_ro = (v == "1");
    else if (k == "hd3_ro") g_cfg.hd3_ro = (v == "1");
    else if (k == "cdrom") g_cfg.cdrom = resolve_if_relative(v);
    else if (k == "cdrom_enabled") g_cfg.cdrom_enabled = (v == "1");
    else if (k == "a1000_a1050") g_cfg.a1000_a1050 = (v == "1");
    else if (k == "a1000_fast_card") g_cfg.a1000_fast_card = std::stoi(v);
    else if (k == "a1000_fast_kb") g_cfg.a1000_fast_kb = std::stoi(v);
    else if (k == "a500_trapdoor") g_cfg.a500_trapdoor = std::stoi(v);
    else if (k == "a500_fast_card") g_cfg.a500_fast_card = std::stoi(v);
    else if (k == "exp8000_ram_mb") g_cfg.exp8000_ram_mb = std::stoi(v);
    else if (k == "exp8000_68010") g_cfg.exp8000_68010 = (v == "1");
    else if (k == "exp8000_fpu_mhz") g_cfg.exp8000_fpu_mhz = std::stoi(v);
    else if (k == "a601_kb") g_cfg.a601_kb = std::stoi(v);
    else if (k == "zorro2_ram_card") g_cfg.zorro2_ram_card = std::stoi(v);
    else if (k == "zorro2_ram_mb") g_cfg.zorro2_ram_mb = std::stoi(v);
    else if (k == "a2232") g_cfg.a2232 = (v == "1");
    else if (k == "a2232_out_file") g_cfg.a2232_out_file = v;
    else if (k == "a2232_in_file") g_cfg.a2232_in_file = resolve_if_relative(v);
    else if (k == "a600_accel") g_cfg.a600_accel = std::stoi(v);
    else if (k == "a620_ram_mb") g_cfg.a620_ram_mb = std::stoi(v);
    else if (k == "a630_ram_mb") g_cfg.a630_ram_mb = std::stoi(v);
    else if (k == "a630_mhz") g_cfg.a630_mhz = std::stoi(v);
    else if (k == "a1200_accel") g_cfg.a1200_accel = std::stoi(v);
    else if (k == "a1200_vampire_ram_mb") g_cfg.a1200_vampire_ram_mb = std::stoi(v);
    else if (k == "mmu_maprom") g_cfg.mmu_maprom = (v == "1");
    else if (k == "pcmcia_type") g_cfg.pcmcia_type = std::stoi(v);
    else if (k == "pcmcia_size_mb") g_cfg.pcmcia_size_mb = std::stoi(v);
    else if (k == "pcmcia_flash") g_cfg.pcmcia_flash = resolve_if_relative(v);
    else if (k == "cdtv") g_cfg.cdtv = (v == "1");
    else if (k == "cdtv_fmv") g_cfg.cdtv_fmv = (v == "1");
    else if (k == "cdtv_sram") g_cfg.cdtv_sram = resolve_if_relative(v);
    else if (k == "cd32") g_cfg.cd32 = (v == "1");
    else if (k == "cd32_ext_floppy") g_cfg.cd32_ext_floppy = (v == "1");
    else if (k == "cd32_nvram") g_cfg.cd32_nvram = resolve_if_relative(v);
    else if (k == "a570_ram_2mb") g_cfg.a570_ram_2mb = (v == "1");
    if (k == "a3000") g_cfg.a3000 = std::stoi(v);
    else if (k == "a3000_mhz") g_cfg.a3000_mhz = std::stoi(v);
    else if (k == "a3000_chip_mb") g_cfg.a3000_chip_mb = std::stoi(v);
    else if (k == "a3000_ram_mb") g_cfg.a3000_ram_mb = std::stoi(v);
    else if (k == "a3000_accel") g_cfg.a3000_accel = std::stoi(v);
    else if (k == "a3000_accel_mhz") g_cfg.a3000_accel_mhz = std::stoi(v);
    else if (k == "a3000_accel_ram_mb") g_cfg.a3000_accel_ram_mb = std::stoi(v);
    else if (k == "a4000") g_cfg.a4000 = std::stoi(v);
    else if (k == "a4000_ram_mb") g_cfg.a4000_ram_mb = std::stoi(v);
    else if (k == "aaa") g_cfg.aaa = std::stoi(v) != 0;
    else if (k == "cpu64") g_cfg.cpu64 = std::stoi(v) != 0;
    else if (k == "work_disk_off") g_cfg.no_work_disk = v == "1";
    else if (k == "all_menus") g_all_menus = v == "1";
    else if (k == "aaa_modes_patch") g_cfg.aaa_modes_patch = std::stoi(v) != 0;
    else if (k == "a4000_accel") g_cfg.a4000_accel = std::stoi(v);
    else if (k == "a4000_accel_mhz") g_cfg.a4000_accel_mhz = std::stoi(v);
    else if (k == "a4000_accel_ram_mb") g_cfg.a4000_accel_ram_mb = std::stoi(v);
    else if (k == "walker") g_cfg.walker = (v == "1");
    else if (k == "walker_cpu_mhz") g_cfg.walker_cpu_mhz = std::stoi(v);
    else if (k == "walker_ram_mb") g_cfg.walker_ram_mb = std::stoi(v);
    else if (k == "walker_fpu") g_cfg.walker_fpu = (v == "1");
    else if (k == "cstorm_68k_type") g_cfg.cstorm_68k_type = std::stoi(v);
    else if (k == "ppc_mhz") g_cfg.ppc_mhz = std::stoi(v);
    else if (k == "cybervision_ppc") g_cfg.cybervision_ppc = (v == "1");
    else if (k == "accel_scsi_enabled") g_cfg.accel_scsi_enabled = (v == "1");
    else if (k == "scsi_hd0") g_cfg.scsi_hd0 = resolve_if_relative(v);
    else if (k == "scsi_hd1") g_cfg.scsi_hd1 = resolve_if_relative(v);
    else if (k == "z3_ram_mb") g_cfg.z3_ram_mb = std::stoi(v);
    else if (k == "amber") g_cfg.amber = (v == "1");
    else if (k == "hd_floppy") g_cfg.hd_floppy = (v == "1");
    else if (k == "tiga") g_cfg.tiga = (v == "1");
    else if (k == "tape_path") g_cfg.tape_path = resolve_if_relative(v);
    else if (k == "a2090") g_cfg.a2090 = (v == "1");
    else if (k == "commodore_scsi_ctrl") g_cfg.commodore_scsi_ctrl = std::stoi(v);
    else if (k == "a2091_ram_kb") g_cfg.a2091_ram_kb = std::stoi(v);
    else if (k == "a570_scsi") g_cfg.a570_scsi = (v == "1");
    else if (k == "cdtv_scsi") g_cfg.cdtv_scsi = (v == "1");
    else if (k == "a2031_video") g_cfg.a2031_video = (v == "1");
    else if (k == "a520_modulator") g_cfg.a520_modulator = (v == "1");
    else if (k == "cd32_fmv") g_cfg.cd32_fmv = (v == "1");
    else if (k == "blizzppc_68k_type") g_cfg.blizzppc_68k_type = std::stoi(v);
    else if (k == "blizzppc_68k_mhz") g_cfg.blizzppc_68k_mhz = std::stoi(v);
    else if (k == "blizzppc_ppc_mhz") g_cfg.blizzppc_ppc_mhz = std::stoi(v);
    else if (k == "a2630") g_cfg.a2630 = (v == "1");
    else if (k == "mo_path") g_cfg.mo_path = resolve_if_relative(v);
    else if (k == "cpu_mhz") g_cfg.cpu_mhz = std::stoi(v);
    else if (k == "ntsc") g_cfg.ntsc = (v == "1");
    else if (k == "cpu_override") g_cfg.cpu_override = std::stoi(v);
    else if (k == "fpu_override") g_cfg.fpu_override = std::stoi(v);
    else if (k == "mmu_override") g_cfg.mmu_override = std::stoi(v);
    else if (k == "a500_a562_rtc") g_cfg.a500_a562_rtc = (v == "1");
    else if (k == "rtg_card") g_cfg.rtg_card = std::stoi(v);
    else if (k == "rtg_vram_mb") g_cfg.rtg_vram_mb = std::stoi(v);
    else if (k == "display_input_mode") g_cfg.display_input_mode = std::clamp(std::stoi(v), 0, 4);
    else if (k == "pistorm_sd_path") g_cfg.pistorm_sd_path = v;
    else if (k == "net_card") g_cfg.net_card = std::stoi(v);
    else if (k == "bsdsocket") g_cfg.bsdsocket = (v == "1");
    else if (k == "pegasos2") g_cfg.pegasos2 = std::clamp(std::stoi(v), 0, 2);
    else if (k == "pegasos2_ram_mb") g_cfg.pegasos2_ram_mb = std::stoi(v);
    else if (k == "pegasos2_radeon9250") g_cfg.pegasos2_radeon9250 = (v == "1");
    else if (k == "pegasos2_rom") g_cfg.pegasos2_rom = v;
    else if (k == "pegasos2_serial_out") g_cfg.pegasos2_serial_out = v;
    else if (k == "pegasos2_serial_in") g_cfg.pegasos2_serial_in = v;
    else if (k == "sam460") g_cfg.sam460 = std::clamp(std::stoi(v), 0, 2);
    else if (k == "sam460_cpu_mhz") g_cfg.sam460_cpu_mhz = std::stoi(v);
    else if (k == "sam460_gfx") g_cfg.sam460_gfx = std::clamp(std::stoi(v), 0, 2);
    else if (k == "sam460_envy24ht") g_cfg.sam460_envy24ht = (v == "1");
    else if (k == "sam460_sata_card") g_cfg.sam460_sata_card = std::clamp(std::stoi(v), 0, 1);
    else if (k == "sam460_uboot_rom") g_cfg.sam460_uboot_rom = v;
    else if (k == "sam460_hd_folder") g_cfg.sam460_hd_folder = v;
    else if (k == "sam460_serial_out") g_cfg.sam460_serial_out = v;
    else if (k == "sam460_serial_in") g_cfg.sam460_serial_in = v;
    else if (k == "net_a2065_emu") g_cfg.net_a2065_emu = (v == "1");
    else if (k == "net_a560_ram_kb") g_cfg.net_a560_ram_kb = std::stoi(v);
    else if (k == "net_qnet1200_ram_mb") g_cfg.net_qnet1200_ram_mb = std::stoi(v);
    else if (k == "net_qnet1200_fpu") g_cfg.net_qnet1200_fpu = (v == "1");
    else if (k == "scsi_card") g_cfg.scsi_card = std::stoi(v);
    else if (k == "scsi_card_ram_mb") g_cfg.scsi_card_ram_mb = std::stoi(v);
    else if (k == "micronik_z3i") g_cfg.micronik_z3i = (v == "1");
    else if (k == "micronik_z3i_ram_mb") g_cfg.micronik_z3i_ram_mb = std::stoi(v);
    else if (k == "micronik_z3i_scsi") g_cfg.micronik_z3i_scsi = (v == "1");
    else if (k == "ram_card") g_cfg.ram_card = std::stoi(v);
    else if (k == "ram_card_kb") g_cfg.ram_card_kb = static_cast<uint32_t>(std::stoul(v));
    else if (k == "ram_card_pcmcia_ok") g_cfg.ram_card_pcmcia_ok = (v == "1");
    else if (k == "ram_card_fpu") g_cfg.ram_card_fpu = (v == "1");
    else if (k == "ram_card_fpu_mhz") g_cfg.ram_card_fpu_mhz = std::stoi(v);
    else if (k == "audio_card") g_cfg.audio_card = std::stoi(v);
    else if (k == "audio_sampler_source") g_cfg.audio_sampler_source = std::stoi(v);
    else if (k == "audio_gain_pct") g_cfg.audio_gain_pct = std::stoi(v);
    else if (k == "misc_proc_card") g_cfg.misc_proc_card = std::stoi(v);
    else if (k == "misc_proc_mhz") g_cfg.misc_proc_mhz = std::stoi(v);
    else if (k == "misc_proc_ram_mb") g_cfg.misc_proc_ram_mb = std::stoi(v);
    else if (k == "misc_proc_fpu") g_cfg.misc_proc_fpu = (v == "1");
    else if (k == "usb_io_card") g_cfg.usb_io_card = std::stoi(v);
    else if (k == "usb_storage_path") g_cfg.usb_storage_path = resolve_if_relative(v);
    if (k == "bridge_card") g_cfg.bridge_card = std::stoi(v);
    else if (k == "pc_hd_path") g_cfg.pc_hd_path = resolve_if_relative(v);
    else if (k == "pc_host_folder") g_cfg.pc_host_folder = resolve_if_relative(v);
    else if (k == "pc_share_cdrom") g_cfg.pc_share_cdrom = (v == "1");
    else if (k == "amiga_host_folder") g_cfg.amiga_host_folder = resolve_if_relative(v);
    else if (k == "misc_expansion_card") g_cfg.misc_expansion_card = std::stoi(v);
    else if (k == "system_board_card") g_cfg.system_board_card = std::stoi(v);
    else if (k == "system_board_rom") g_cfg.system_board_rom = resolve_if_relative(v);
    else if (k == "busboard_card") g_cfg.busboard_card = std::stoi(v);
    else if (k == "pci_gpu_card") g_cfg.pci_gpu_card = std::stoi(v);
    else if (k == "pci_sound_card") g_cfg.pci_sound_card = std::stoi(v);
    else if (k == "pci_net_card") g_cfg.pci_net_card = std::stoi(v);
    else if (k == "pci_usb_card") g_cfg.pci_usb_card = std::stoi(v);
    else if (k == "secondary_exp_flags") g_cfg.secondary_exp_flags = static_cast<uint32_t>(std::stoul(v));
    else if (k == "agnus_model") g_cfg.agnus_model = std::stoi(v);
    else if (k == "denise_model") g_cfg.denise_model = std::stoi(v);
    else if (k == "paula_model") g_cfg.paula_model = std::stoi(v);
    else if (k == "gary_model") g_cfg.gary_model = std::stoi(v);
    else if (k == "ramsey_model") g_cfg.ramsey_model = std::stoi(v);
    else if (k == "dmac_model") g_cfg.dmac_model = std::stoi(v);
    else if (k == "buster_model") g_cfg.buster_model = std::stoi(v);
    else if (k == "scsi_hd0_ro") g_cfg.scsi_hd0_ro = (v == "1");
    else if (k == "scsi_hd1_ro") g_cfg.scsi_hd1_ro = (v == "1");
    else if (k == "mo_ro") g_cfg.mo_ro = (v == "1");
    else if (k == "a3000_apollo_scsi") g_cfg.a3000_apollo_scsi = (v == "1");
    else if (k == "port0") g_cfg.port0 = std::stoi(v);
    else if (k == "port1") g_cfg.port1 = std::stoi(v);
    else if (k == "printer") g_cfg.printer = (v == "1");
    else if (k == "printer_model") g_cfg.printer_model = std::clamp(std::stoi(v), 0, a500::PrintSpool::kModelCount - 1);
    else if (k == "printer_idle_ms") g_cfg.printer_idle_ms = std::stoi(v);
    else if (k == "printer_dir") g_cfg.printer_dir = v;
    else if (k == "ghostscript") g_cfg.ghostscript = v;
    else if (k == "status_bar") g_status_bar = (v == "1");
  }
}

bool cfg_provides_z2(const a500::Config& c) {
  if (c.a1500 || c.a2000 || c.a2500 != 0) return true;
  if (c.a1200 && c.micronik_z3i) return true;
  if (c.busboard_card > 0) {
    const bool is_a500 = !c.a1000 && !c.a1500 && !c.a2000 && c.a2500 == 0 && !c.a600 &&
                         !c.a1200 && !c.cdtv && !c.cd32 && c.a3000 == 0 && c.a4000 == 0;
    const bool is_a2000 = c.a1500 || c.a2000 || c.a2500 != 0;
    if (a500::PciBusBoard::is_compatible(c.busboard_card, is_a500, c.a1200, is_a2000, c.a3000 != 0, c.a4000 != 0)) {
      if (const auto* binf = a500::PciBusBoard::card_info(c.busboard_card)) return binf->provides_z2;
    }
  }
  return false;
}

bool cfg_provides_z3(const a500::Config& c) {
  if (c.a3000 != 0 || c.a4000 != 0) return true;
  if (c.a1200 && c.micronik_z3i) return true;
  if (c.busboard_card > 0) {
    const bool is_a500 = !c.a1000 && !c.a1500 && !c.a2000 && c.a2500 == 0 && !c.a600 &&
                         !c.a1200 && !c.walker && !c.cdtv && !c.cd32 && c.a3000 == 0 && c.a4000 == 0;
    const bool is_a2000 = c.a1500 || c.a2000 || c.a2500 != 0;
    if (a500::PciBusBoard::is_compatible(c.busboard_card, is_a500, c.a1200 || c.walker, is_a2000, c.a3000 != 0, c.a4000 != 0)) {
      if (const auto* binf = a500::PciBusBoard::card_info(c.busboard_card)) return binf->provides_z3;
    }
  }
  return false;
}

bool cfg_provides_pci(const a500::Config& c) {
  if (c.a1200 && c.micronik_z3i) return true;
  if (c.misc_proc_card == 160 || a500::Machine::is_voodoo_rtg_card(c.rtg_card)) return true;
  if (c.busboard_card > 0) {
    const bool is_a500 = !c.a1000 && !c.a1500 && !c.a2000 && c.a2500 == 0 && !c.a600 &&
                         !c.a1200 && !c.walker && !c.cdtv && !c.cd32 && c.a3000 == 0 && c.a4000 == 0;
    const bool is_a2000 = c.a1500 || c.a2000 || c.a2500 != 0;
    if (a500::PciBusBoard::is_compatible(c.busboard_card, is_a500, c.a1200 || c.walker, is_a2000, c.a3000 != 0, c.a4000 != 0)) {
      if (const auto* binf = a500::PciBusBoard::card_info(c.busboard_card)) return binf->provides_pci;
    }
  }
  return false;
}

std::string default_snapshot_path() {
  return ini_path("a500-default-snapshot.ini");
}

void save_roms() {
  int mid = (g_active_model_id != 0) ? g_active_model_id : current_model_id();
  g_active_model_id = mid;
  {
    std::ofstream o(ini_path("a500-roms.ini"));
    if (o) write_cfg_to_stream(o, mid);
  }
  {
    std::ofstream pm(model_ini_path(mid));
    if (pm) write_cfg_to_stream(pm, mid);
  }
}

bool save_snapshot_to_file(const std::string& path) {
  int mid = (g_active_model_id != 0) ? g_active_model_id : current_model_id();
  g_active_model_id = mid;
  std::error_code ec;
  std::filesystem::path fp(widen(path));
  if (fp.has_parent_path()) std::filesystem::create_directories(fp.parent_path(), ec);
  std::ofstream o(fp);
  if (!o) return false;
  write_cfg_to_stream(o, mid);
  return o.good();
}

void save_default_snapshot() {
  save_roms();
  save_video();
  save_snapshot_to_file(default_snapshot_path());
  save_snapshot_to_file((exe_dir() / "snapshots" / "default_startup.a500snap").string());
}

bool load_snapshot_from_file(const std::string& path) {
  std::ifstream in(widen(path));
  if (!in) return false;
  g_cfg = a500::Config{};
  g_cfg.aaa = true;  // snapshots saved before these keys existed do not name them
  g_cfg.cpu64 = true;
  g_cfg.a1000 = false;
  g_cfg.a500_plus = false;
  g_cfg.a600 = false;
  g_cfg.slow_ram = true;
  g_cfg.side = 2;
  g_cfg.kickstart = resolve_asset("roms/kick13.rom", "kick13.rom");
  g_cfg.boot_rom = resolve_asset("roms/guru/gururomgvp.bin");
  g_cfg.a530_rom = resolve_asset("roms/guru/gururomgvp.bin");
  read_cfg_from_stream(in);
  if (g_active_model_id == 0) {
    g_active_model_id = current_model_id();
  }
  return true;
}

bool load_default_snapshot() {
  if (load_snapshot_from_file(default_snapshot_path())) return true;
  return load_snapshot_from_file((exe_dir() / "snapshots" / "default_startup.a500snap").string());
}

void load_roms() {
  if (load_default_snapshot()) return;
  std::ifstream in(ini_path("a500-roms.ini"));
  if (!in) return;
  read_cfg_from_stream(in);
  if (g_active_model_id == 0) {
    g_active_model_id = current_model_id();
  }
}

bool load_model_profile(int model_id) {
  std::ifstream in(model_ini_path(model_id));
  if (!in) return false;
  read_cfg_from_stream(in);
  g_active_model_id = model_id;
  return true;
}

bool g_prn_pdf_dialog = true;

void report_hd_image_error(HWND owner) {
  if (!g_mac || g_mac->hd_image_error().empty()) return;
  MessageBoxW(owner, widen(g_mac->hd_image_error()).c_str(), L"Hard Drives", MB_OK | MB_ICONWARNING);
}

void rebuild() {
  if (g_cfg.bridge_card > 0) {
    if (g_cfg.pc_hd_path.empty()) {
      std::string def_pc = resolve_asset("disks/pc_freedos_20mb.img");
      if (def_pc.empty()) def_pc = (exe_dir() / "disks" / "pc_freedos_20mb.img").string();
      g_cfg.pc_hd_path = def_pc;
    }
    if (g_cfg.pc_host_folder.empty()) {
      std::string def_dir = resolve_asset("pc_shared");
      if (def_dir.empty()) def_dir = (exe_dir() / "pc_shared").string();
      g_cfg.pc_host_folder = def_dir;
    }
  }
  if (!g_cfg.cd32 && !g_cfg.cdtv && (!g_cfg.hdf.empty() || !g_cfg.scsi_hd0.empty()) &&
      g_cfg.hd1.empty() && g_cfg.scsi_hd1.empty() && !g_cfg.no_work_disk) {
    g_cfg.hd1 = a500::ensure_work_hdf((exe_dir() / "disks" / "work.hdf").string());
  }
  if (g_exp_staging_mode) {
    update_window_title();
    sync_disks_window();
    a500::expwin::refresh_window();
    a500::expwin::refresh_bridge_console();
    return;
  }
  for (int i = 0; i < 128; ++i) g_key_down[i] = false;
  a500::PrintSpoolConfig pc;
  pc.directory = g_cfg.printer_dir.empty() ? "prints" : g_cfg.printer_dir;
  pc.ghostscript = g_cfg.ghostscript;
  pc.idle_ms = g_cfg.printer_idle_ms;
  pc.model = static_cast<a500::PrinterModel>(std::clamp(g_cfg.printer_model, 0, a500::PrintSpool::kModelCount - 1));
  pc.prompt_pdf_dialog = g_prn_pdf_dialog;
  pc.choose_pdf_path = [](const std::string& default_pdf_path) -> std::string {
    if (g_mouse_captured) release_mouse();
    wchar_t buf[MAX_PATH] = {};
    std::wstring wdef = widen(default_pdf_path);
    wcsncpy_s(buf, wdef.c_str(), _TRUNCATE);
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = L"PDF Document (*.pdf)\0*.pdf\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = L"Save Emulated Printer Output as PDF";
    ofn.lpstrDefExt = L"pdf";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetSaveFileNameW(&ofn)) {
      std::string chosen = narrow(buf);
      if (chosen.size() < 4 || _stricmp(chosen.c_str() + chosen.size() - 4, ".pdf") != 0) chosen += ".pdf";
      return chosen;
    }
    return default_pdf_path;
  };
  g_mac.reset();  // first: two machines need twice the memory, and this one still has the disks open
  g_print = std::make_unique<a500::PrintSpool>(pc);
  {
    const auto shared = shared_folder();
    std::error_code ec;
    std::filesystem::create_directories(shared, ec);
    const auto name = shared.u8string();
    g_cfg.pc_share.assign(name.begin(), name.end());
  }
  g_mac = std::make_unique<a500::Machine>(g_cfg);
  if (g_mac->aaa_disk_report().applied) {
    // First launch: also leave copies of the AAA tools and the readme on the PC side.
    const std::filesystem::path patches = exe_dir() / "media" / "patches";
    std::error_code ec;
    const auto size = std::filesystem::file_size(patches / "AAABoing", ec);
    if (ec || size != a500::aaa_boing_demo().size()) a500::write_aaa_os_patches(patches.string());
  }
  if (g_mac->rtg().enabled() && g_cfg.rtg_card == 0) {
    g_cfg.rtg_card = g_mac->rtg().card_id();
  }
  g_mac->set_print_sink(g_print.get());
  g_paused = false;
  g_mouse_dx = 0;
  g_mouse_dy = 0;
  g_audio.clear();
  if (g_hwnd) SetTimer(g_hwnd, 1, 10, nullptr);
  check_video_menu();
  update_window_title();
  sync_disks_window();
  a500::expwin::refresh_bridge_console();
  report_hd_image_error(g_hwnd);
}

LARGE_INTEGER g_qpc_freq{};
LARGE_INTEGER g_qpc_last{};
double g_frame_accum = 0.0;
ULONGLONG g_paint_ended_ms = 0;
ULONGLONG g_paint_took_ms = 0;
bool g_host_pen_active = false;
ULONGLONG g_last_tablet_probe_ms = 0;
bool g_host_tablet_present_cached = false;

bool detect_host_graphics_tablet() {
  if (g_host_pen_active) return true;
  ULONGLONG now = GetTickCount64();
  if (now - g_last_tablet_probe_ms < 2000ULL) return g_host_tablet_present_cached;
  g_last_tablet_probe_ms = now;

  // 1. Check Windows Digitizer capabilities (SM_DIGITIZER = 94; NID_INTEGRATED_PEN = 0x04, NID_EXTERNAL_PEN = 0x08)
  int dig = GetSystemMetrics(94);
  if ((dig & (0x04 | 0x08)) != 0) {
    g_host_tablet_present_cached = true;
    return true;
  }

  // 2. Dynamically probe Wintab32.dll (Wacom / Huion / XP-Pen / Genius Wintab driver)
  static HMODULE s_wintab = LoadLibraryW(L"Wintab32.dll");
  if (s_wintab) {
    using WTInfoAFn = UINT(WINAPI*)(UINT, UINT, LPVOID);
    static auto fn_wtinfo = reinterpret_cast<WTInfoAFn>(GetProcAddress(s_wintab, "WTInfoA"));
    if (fn_wtinfo && fn_wtinfo(0, 0, nullptr) != 0) {
      g_host_tablet_present_cached = true;
      return true;
    }
  }
  g_host_tablet_present_cached = false;
  return false;
}

void poll_gamepad_input() {
  if (!g_mac) return;
  auto norm_axis = [](SHORT v, SHORT deadzone = 2800) -> float {
    if (v > -deadzone && v < deadzone) return 0.0f;
    if (v <= -32767) return -1.0f;
    if (v >= 32767) return 1.0f;
    return static_cast<float>(v) / 32767.0f;
  };

  XINPUT_STATE xs{};
  if (XInputGetState(0, &xs) == ERROR_SUCCESS) {
    auto stick = [&](int port) {
      if (!g_mac || g_mac->port_device(port) != 1) return;
      int x = 0, y = 0;
      SHORT sx = xs.Gamepad.sThumbLX;
      SHORT sy = xs.Gamepad.sThumbLY;
      if (sx > 8000 || (xs.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT)) x = 1;
      if (sx < -8000 || (xs.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_LEFT)) x = -1;
      if (sy > 8000 || (xs.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_UP)) y = -1;
      if (sy < -8000 || (xs.Gamepad.wButtons & XINPUT_GAMEPAD_DPAD_DOWN)) y = 1;
      bool fire = (xs.Gamepad.wButtons & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B)) != 0;
      g_mac->set_port_digital(port, x, y, fire);
    };
    stick(0);
    stick(1);

    // Map Windows joypad analogue thumbsticks & triggers to Interactive Digital Devices Amiga Smart Port (POT1DAT / POT0DAT)
    float lx = norm_axis(xs.Gamepad.sThumbLX);
    float ly = -norm_axis(xs.Gamepad.sThumbLY);  // Amiga POT Y: 0=forward/up, 255=back/down
    float rx = norm_axis(xs.Gamepad.sThumbRX);
    float ry = -norm_axis(xs.Gamepad.sThumbRY);
    if (rx == 0.0f && (xs.Gamepad.bLeftTrigger > 16 || xs.Gamepad.bRightTrigger > 16)) {
      rx = (static_cast<int>(xs.Gamepad.bRightTrigger) - static_cast<int>(xs.Gamepad.bLeftTrigger)) / 255.0f;
    }
    uint8_t btns1 = 0;
    if ((xs.Gamepad.wButtons & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_RIGHT_SHOULDER)) || xs.Gamepad.bRightTrigger > 64) btns1 |= 0x01u;
    if ((xs.Gamepad.wButtons & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_LEFT_SHOULDER)) || xs.Gamepad.bLeftTrigger > 64) btns1 |= 0x02u;
    if (xs.Gamepad.wButtons & XINPUT_GAMEPAD_X) btns1 |= 0x04u;
    if (xs.Gamepad.wButtons & XINPUT_GAMEPAD_Y) btns1 |= 0x08u;

    uint8_t btns0 = static_cast<uint8_t>((btns1 >> 1) & 0x07u);
    XINPUT_STATE xs1{};
    if (XInputGetState(1, &xs1) == ERROR_SUCCESS) {
      rx = norm_axis(xs1.Gamepad.sThumbLX);
      ry = -norm_axis(xs1.Gamepad.sThumbLY);
      btns0 = 0;
      if ((xs1.Gamepad.wButtons & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_RIGHT_SHOULDER)) || xs1.Gamepad.bRightTrigger > 64) btns0 |= 0x01u;
      if ((xs1.Gamepad.wButtons & (XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_LEFT_SHOULDER)) || xs1.Gamepad.bLeftTrigger > 64) btns0 |= 0x02u;
      if (xs1.Gamepad.wButtons & XINPUT_GAMEPAD_X) btns0 |= 0x04u;
      if (xs1.Gamepad.wButtons & XINPUT_GAMEPAD_Y) btns0 |= 0x08u;
    }
    g_mac->set_analog_joystick(1, lx, ly, btns1, true);
    g_mac->set_analog_joystick(0, rx, ry, btns0, true);
  } else {
    // Fallback to Windows Multimedia Joystick API (joyGetPosEx in winmm.lib) for USB Flight Sticks / DirectInput Joypads
    JOYINFOEX ji{};
    ji.dwSize = sizeof(ji);
    ji.dwFlags = JOY_RETURNALL;
    if (joyGetPosEx(JOYSTICKID1, &ji) == JOYERR_NOERROR) {
      float lx = (static_cast<float>(ji.dwXpos) - 32767.5f) / 32767.5f;
      float ly = (static_cast<float>(ji.dwYpos) - 32767.5f) / 32767.5f;
      float rx = (static_cast<float>(ji.dwRpos) - 32767.5f) / 32767.5f;
      float ry = (static_cast<float>(ji.dwZpos) - 32767.5f) / 32767.5f;
      uint8_t btns1 = static_cast<uint8_t>(ji.dwButtons & 0x0Fu);
      uint8_t btns0 = static_cast<uint8_t>((ji.dwButtons >> 1) & 0x0Fu);
      g_mac->set_analog_joystick(1, lx, ly, btns1, true);
      g_mac->set_analog_joystick(0, rx, ry, btns0, true);
    } else if (g_mac->misc_exp().host_joypad_connected()) {
      g_mac->set_analog_joystick(1, 0.0f, 0.0f, 0, false);
      g_mac->set_analog_joystick(0, 0.0f, 0.0f, 0, false);
    }
  }

  // Poll Host Graphics Tablet state for Anakin Research Easyl (#106) & Datel Genitizer / Genius GT-906 (#107)
  if (g_mac->misc_exp().is_graphics_tablet() && !g_host_pen_active) {
    bool tab_present = detect_host_graphics_tablet();
    if (!tab_present) {
      if (g_mac->misc_exp().host_tablet_connected()) {
        g_mac->set_graphics_tablet_state(false, 0.5f, 0.5f, 0.0f, 0, false);
      }
    } else if (g_hwnd) {
      POINT pt{};
      RECT cr{};
      if (GetCursorPos(&pt) && ScreenToClient(g_hwnd, &pt) && GetClientRect(g_hwnd, &cr)) {
        DisplayGeom dg = compute_display_geom(cr.right, cr.bottom);
        int sw = std::max<int>(1, dg.screen_client.right - dg.screen_client.left);
        int sh = std::max<int>(1, dg.screen_client.bottom - dg.screen_client.top);
        float nx = std::clamp(static_cast<float>(pt.x - dg.screen_client.left) / static_cast<float>(sw), 0.0f, 1.0f);
        float ny = std::clamp(static_cast<float>(pt.y - dg.screen_client.top) / static_cast<float>(sh), 0.0f, 1.0f);
        bool tip = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        bool barrel = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
        uint8_t btns = static_cast<uint8_t>((tip ? 0x01u : 0u) | (barrel ? 0x02u : 0u));
        g_mac->set_graphics_tablet_state(true, nx, ny, tip ? 0.75f : 0.0f, btns, true);
      }
    }
  }
}

void step_realtime_emulation(HWND hwnd) {
  if (g_startup_screen) {
    QueryPerformanceCounter(&g_qpc_last);
    g_frame_accum = 0.0;
    if (hwnd) InvalidateRect(hwnd, nullptr, FALSE);
    return;
  }
  if (!g_mac || g_paused || g_mac->turbo_io_active()) {
    QueryPerformanceCounter(&g_qpc_last);
    g_frame_accum = 0.0;
    return;
  }
  if (g_qpc_freq.QuadPart == 0) {
    QueryPerformanceFrequency(&g_qpc_freq);
    QueryPerformanceCounter(&g_qpc_last);
  }
  LARGE_INTEGER now{};
  QueryPerformanceCounter(&now);
  double dt = static_cast<double>(now.QuadPart - g_qpc_last.QuadPart) /
              static_cast<double>(g_qpc_freq.QuadPart);
  g_qpc_last = now;
  if (dt < 0.0) dt = 0.0;
  g_frame_accum += dt;

  const double frame_period = g_mac->is_pal() ? (1.0 / 50.0) : (1.0 / 59.94);
  // After a hold-up the missed frames are made up for, or the sound would have a gap as long as the
  // hold-up. Longer ones are a closed laptop or a debugger, and are skipped.
  constexpr double kMaxCatchUp = 0.25;
  constexpr double kMaxBusy = 0.04;  // before the window gets a turn
  g_frame_accum = std::min(g_frame_accum, kMaxCatchUp);
  const auto busy = [&] {
    LARGE_INTEGER t{};
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart - now.QuadPart) / static_cast<double>(g_qpc_freq.QuadPart);
  };
  int stepped = 0;
  while (g_frame_accum >= frame_period && (stepped < 2 || busy() < kMaxBusy)) {
    g_frame_accum -= frame_period;
    poll_gamepad_input();
    flush_mouse_delta();
    g_mac->run_frame();
    g_audio.submit(g_mac->audio_stereo(), g_mac->audio_sample_rate());
    ++stepped;
    if (g_mac->debug_bp_hit()) {
      a500::asmide::notify_emulation_step();
      break;
    }
  }
  if (stepped > 0 && hwnd) {
    // Sound comes first: while behind, show at most ten pictures a second, and spend no more than a
    // fifth of the time on them. One a second is always shown.
    const ULONGLONG wait = std::clamp<ULONGLONG>(g_paint_took_ms * 4, 100, 1000);
    if (g_frame_accum >= frame_period && GetTickCount64() - g_paint_ended_ms < wait) return;
    InvalidateRect(hwnd, nullptr, FALSE);
    sync_disks_window();
  }
}

// Keeps Windows from slowing the emulator down when other programs are busy or its window is covered.
void ask_for_steady_timing() {
  timeBeginPeriod(1);
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
  // PROCESS_POWER_THROTTLING_STATE: version, which settings to choose, and off for each of them.
  struct {
    ULONG version, control, state;
  } throttling{1, 0, 0};
  using Set = BOOL(WINAPI*)(HANDLE, int, LPVOID, DWORD);
  const auto set = reinterpret_cast<Set>(
      reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessInformation")));
  if (!set) return;  // Windows 7
  constexpr int kPowerThrottling = 4;
  for (const ULONG control : {5ul, 1ul}) {  // execution speed and timer resolution; Windows 10 knows only the first
    throttling.control = control;
    if (set(GetCurrentProcess(), kPowerThrottling, &throttling, sizeof throttling)) return;
  }
}

void check_turbo_menu() {
  UINT fl = MF_BYCOMMAND | (g_cfg.turbo_floppy ? MF_CHECKED : MF_UNCHECKED);
  UINT hd = MF_BYCOMMAND | (g_cfg.turbo_hd ? MF_CHECKED : MF_UNCHECKED);
  CheckMenuItem(g_menu, kIdEmuTurboFloppy, fl);
  CheckMenuItem(g_menu, kIdDiskTurboFloppy, fl);
  CheckMenuItem(g_menu, kIdEmuTurboHd, hd);
  CheckMenuItem(g_menu, kIdHdTurbo, hd);
}

bool cdrom_model_ok() {
  return g_cfg.cd32 || g_cfg.cdtv || g_cfg.walker ||
         (g_cfg.side == 3 && !g_cfg.a600 && !g_cfg.a1200 && !g_cfg.a1000 && !g_cfg.cdtv && !g_cfg.cd32 && g_cfg.a3000 == 0 && g_cfg.a4000 == 0 && !g_cfg.walker) ||
         g_cfg.a3000 != 0 || g_cfg.a4000 != 0 || g_cfg.a2500 != 0;
}

int current_model_id();

std::string default_hdf_filename_for_current_model() {
  int mid = current_model_id();
  switch (mid) {
    case kIdModelA500HD8:
      return (g_cfg.hdf.find("hd8plus.hdf") != std::string::npos &&
              g_cfg.hdf.find("a500_hd8plus.hdf") == std::string::npos)
                 ? "hd8plus.hdf"
                 : "a500_hd8plus.hdf";
    case kIdModelA500A530:
      return (g_cfg.hdf.find("a530.hdf") != std::string::npos &&
              g_cfg.hdf.find("a500_a530.hdf") == std::string::npos)
                 ? "a530.hdf"
                 : "a500_a530.hdf";
    case kIdModelA2000HD:    return "a2000hd.hdf";
    case kIdModelA2500A_20:  return "a2500a_020.hdf";
    case kIdModelA2500A_30:  return "a2500a_030.hdf";
    case kIdModelA2500B_20:  return "a2500b_020.hdf";
    case kIdModelA2500B_30:  return "a2500b_030.hdf";
    case kIdModelA2500UX:    return "a2500ux_amix.hdf";
    case kIdModelA600HD:     return "a600hd-40mb.hdf";
    case kIdModelA1200HD:    return "a1200hd-40mb.hdf";
    case kIdModelA3000:      return "a3000_wb20.hdf";
    case kIdModelA3000_31:   return "a3000_wb31.hdf";
    case kIdModelA3000T:     return "a3000t_wb20.hdf";
    case kIdModelA3000T40:   return "a3000t40_wb31.hdf";
    case kIdModelA3000UX:    return "a3000ux_amix.hdf";
    case kIdModelA3500:      return "a3500_wb20.hdf";
    case kIdModelA4000_030:  return "a4000_030_wb31.hdf";
    case kIdModelA4000_040:  return "a4000_040_wb31.hdf";
    case kIdModelA4000T:     return "a4000t_wb31.hdf";
    case kIdModelWalker:     return "walker_hd.hdf";
    case kIdModelA1200HDPiStorm: return "a1200hd_pistorm.hdf";
    case kIdModelA1200HDVampire: return "a1200hd_vampire.hdf";
    default:
      if (g_cfg.walker) return "walker_hd.hdf";
      if (g_cfg.side == 0 && !g_cfg.a1000 && !g_cfg.a600 && !g_cfg.a1200 && !g_cfg.cdtv && !g_cfg.cd32)
        return "hd8plus.hdf";
      if (g_cfg.side == 1 && !g_cfg.a1000 && !g_cfg.a600 && !g_cfg.a1200 && !g_cfg.cdtv && !g_cfg.cd32)
        return "a530.hdf";
      if (g_cfg.scsi_card > 0 && !g_cfg.cd32) {
        if (g_cfg.a1000) return "a1000_scsi_40mb.hdf";
        if (g_cfg.a1500) return "a1500_scsi_40mb.hdf";
        if (g_cfg.a600) return "a600hd-40mb.hdf";
        if (g_cfg.a1200) return "a1200hd-40mb.hdf";
        if (g_cfg.cdtv) return "cdtv_scsi_40mb.hdf";
        if (g_cfg.a500_plus) return "a500plus_scsi_40mb.hdf";
        return "a500_scsi_40mb.hdf";
      }
      return {};
  }
}

void sync_storage_menus() {
  if (!g_menu) return;
  const bool is_ide = g_cfg.a600 || g_cfg.a1200 || g_cfg.a4000 != 0 || g_cfg.walker;
  const bool is_3000 = g_cfg.a3000 != 0;
  const bool is_2500 = g_cfg.a2500 != 0;
  const bool no_hd = g_cfg.cd32 || (g_cfg.cdtv && !g_cfg.cdtv_scsi && g_cfg.scsi_card == 0);
  const bool hd0_ok = !no_hd && (is_ide || is_3000 || is_2500 || g_cfg.side == 0 || g_cfg.side == 1 ||
                                 g_cfg.a2000 || g_cfg.scsi_card > 0 || g_cfg.cdtv_scsi);
  const bool hd1_ok = !no_hd && (is_ide || is_3000 || is_2500 || g_cfg.side == 0 || g_cfg.side == 1 ||
                                 g_cfg.a2000 || g_cfg.scsi_card > 0 || g_cfg.cdtv_scsi);
  const std::string def_hdf = default_hdf_filename_for_current_model();
  const bool can_restore_hd = hd0_ok && !def_hdf.empty() && !resolve_asset(("backups/" + def_hdf).c_str()).empty();
  EnableMenuItem(g_menu, kIdHdRestoreDefault, MF_BYCOMMAND | (can_restore_hd ? MF_ENABLED : MF_GRAYED));
  ModifyMenuW(g_menu, kIdHdAttach + 0, MF_BYCOMMAND | MF_STRING, kIdHdAttach + 0,
              g_cfg.cd32 ? L"Hard Drive Not Supported on CD32"
                         : (g_cfg.cdtv ? L"Hard Drive Not Supported on CDTV"
                                       : (is_ide ? L"Attach HD0 (IDE master)..."
                                                 : (is_3000 ? L"Attach HD0 (A3000 SCSI ID 0)..."
                                                            : ((is_2500 || g_cfg.a2000) ? L"Attach HD0 (Zorro II SCSI ID 0)..."
                                                                                        : L"Attach HD0 (GVP SCSI ID 0)...")))));
  ModifyMenuW(g_menu, kIdHdAttach + 1, MF_BYCOMMAND | MF_STRING, kIdHdAttach + 1,
              g_cfg.cd32 ? L"Hard Drive Not Supported on CD32"
                         : (g_cfg.cdtv ? L"Hard Drive Not Supported on CDTV"
                                       : (is_ide ? L"Attach HD1 (IDE slave)..."
                                                 : L"Attach HD1 (SCSI ID 1)...")));
  EnableMenuItem(g_menu, kIdHdAttach + 0, MF_BYCOMMAND | (hd0_ok ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdHdDetach + 0,
                 MF_BYCOMMAND | ((hd0_ok && !g_cfg.hdf.empty()) ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdHdRo + 0, MF_BYCOMMAND | (hd0_ok ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdHdAttach + 1, MF_BYCOMMAND | (hd1_ok ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdHdDetach + 1,
                 MF_BYCOMMAND | ((hd1_ok && !g_cfg.hd1.empty()) ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdHdRo + 1, MF_BYCOMMAND | (hd1_ok ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdLoadHdf, MF_BYCOMMAND | (hd0_ok ? MF_ENABLED : MF_GRAYED));
  CheckMenuItem(g_menu, kIdHdRo + 0, MF_BYCOMMAND | (g_cfg.hd0_ro ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdHdRo + 1, MF_BYCOMMAND | (g_cfg.hd1_ro ? MF_CHECKED : MF_UNCHECKED));
  EnableMenuItem(g_menu, kIdInsert0, MF_BYCOMMAND | MF_ENABLED);
  EnableMenuItem(g_menu, kIdEject0, MF_BYCOMMAND | MF_ENABLED);
  EnableMenuItem(g_menu, kIdInsert1, MF_BYCOMMAND | ((g_cfg.cd32 || g_cfg.cdtv) ? MF_GRAYED : MF_ENABLED));
  EnableMenuItem(g_menu, kIdEject1, MF_BYCOMMAND | ((g_cfg.cd32 || g_cfg.cdtv) ? MF_GRAYED : MF_ENABLED));
  const bool cd_ok = cdrom_model_ok();
  ModifyMenuW(g_menu, kIdCdEnabled, MF_BYCOMMAND | MF_STRING, kIdCdEnabled,
              cd_ok ? L"CD-ROM Drive Enabled (Walker 4x ATAPI / CD32 / CDTV / A570 / 600HD / 1200HD / A3000)"
                    : L"CD-ROM Drive (Walker / CD32 / CDTV / A570 / 600HD / 1200HD / A3000 Only)");
  EnableMenuItem(g_menu, kIdCdEnabled, MF_BYCOMMAND | (cd_ok ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdCdInsert, MF_BYCOMMAND | (cd_ok ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdCdEject,
                 MF_BYCOMMAND | ((cd_ok && g_mac && g_mac->cdrom_inserted()) ? MF_ENABLED : MF_GRAYED));
  CheckMenuItem(g_menu, kIdCdEnabled,
                MF_BYCOMMAND | ((cd_ok && g_cfg.cdrom_enabled) ? MF_CHECKED : MF_UNCHECKED));
}

int current_model_id() {
  int model_id = kIdModelA500;
  if (g_cfg.sam460 == 2) {
    model_id = kIdModelSam460cr;
  } else if (g_cfg.sam460 == 1) {
    model_id = kIdModelSam460ex;
  } else if (g_cfg.pegasos2 == 2) {
    model_id = kIdModelPegasos2G4;
  } else if (g_cfg.pegasos2 == 1) {
    model_id = kIdModelPegasos2G3;
  } else if (g_cfg.walker) {
    model_id = kIdModelWalker;
  } else if (g_cfg.a3000 == 1) {
    model_id = (g_cfg.kickstart.find("kick31") != std::string::npos ||
                g_cfg.hdf.find("wb31") != std::string::npos)
                   ? kIdModelA3000_31
                   : kIdModelA3000;
  } else if (g_cfg.a3000 == 2) {
    model_id = kIdModelA3000T;
  } else if (g_cfg.a3000 == 3) {
    model_id = kIdModelA3000T40;
  } else if (g_cfg.a3000 == 4) {
    model_id = kIdModelA3000UX;
  } else if (g_cfg.a3000 == 5) {
    model_id = kIdModelA3500;
  } else if (g_cfg.a4000 == 1) {
    model_id = kIdModelA4000_030;
  } else if (g_cfg.a4000 == 2) {
    model_id = kIdModelA4000_040;
  } else if (g_cfg.a4000 == 3) {
    model_id = kIdModelA4000T;
  } else if (g_cfg.a1500) {
    model_id = kIdModelA1500;
  } else if (g_cfg.a2000) {
    model_id = kIdModelA2000HD;
  } else if (g_cfg.a2500 == 1) {
    model_id = (g_cfg.a2500_cpu == 1) ? kIdModelA2500A_30 : kIdModelA2500A_20;
  } else if (g_cfg.a2500 == 2) {
    model_id = (g_cfg.a2500_cpu == 1) ? kIdModelA2500B_30 : kIdModelA2500B_20;
  } else if (g_cfg.a2500 == 3) {
    model_id = kIdModelA2500UX;
  } else if (g_cfg.cdtv) {
    model_id = kIdModelCDTV;
  } else if (g_cfg.cd32) {
    model_id = kIdModelCD32;
  } else if (g_cfg.a1200) {
    if (a500::MiscProcCard::is_pistorm_card(g_cfg.misc_proc_card) &&
        (!g_cfg.hdf.empty() || !g_cfg.hd1.empty())) {
      model_id = kIdModelA1200HDPiStorm;
    } else if ((g_cfg.a1200_accel == 1 || g_cfg.rtg_card == static_cast<int>(a500::RtgCardId::ApolloVampireV4Saga)) &&
               (!g_cfg.hdf.empty() || !g_cfg.hd1.empty())) {
      model_id = kIdModelA1200HDVampire;
    } else if (!g_cfg.hdf.empty() || !g_cfg.hd1.empty()) {
      model_id = kIdModelA1200HD;
    } else if (g_cfg.kickstart.find("kick30") != std::string::npos) {
      model_id = kIdModelA1200_30;
    } else {
      model_id = kIdModelA1200;
    }
  } else if (g_cfg.a1000) {
    model_id = (g_cfg.kickstart.find("boot") != std::string::npos) ? kIdModelA1000Boot : kIdModelA1000;
  } else if (g_cfg.a600) {
    model_id = (g_cfg.hdf.empty() && g_cfg.hd1.empty()) ? kIdModelA600 : kIdModelA600HD;
  } else if (g_cfg.side == 1) {
    model_id = kIdModelA500A530;
  } else if (g_cfg.side == 0) {
    model_id = kIdModelA500HD8;
  } else if (g_cfg.a500_plus) {
    model_id = kIdModelA500Plus;
  } else if (g_cfg.kickstart.find("kick12") != std::string::npos) {
    model_id = kIdModelA500_12;
  }
  return model_id;
}

void check_ram_menu() {
  int model_id = current_model_id();
  for (int id = kIdModelA1000Boot; id <= kIdModelCDTV; ++id) {
    CheckMenuItem(g_menu, id, MF_BYCOMMAND | (id == model_id ? MF_CHECKED : MF_UNCHECKED));
  }
  for (int id = kIdModelA3000; id <= kIdModelSam460cr; ++id) {
    CheckMenuItem(g_menu, id, MF_BYCOMMAND | (id == model_id ? MF_CHECKED : MF_UNCHECKED));
  }
  const bool no_slow = g_cfg.a1000 || g_cfg.a1500 || g_cfg.a2000 || g_cfg.a2500 != 0 || g_cfg.a1200 ||
                       g_cfg.cd32 || g_cfg.cdtv || g_cfg.a3000 != 0 || g_cfg.a4000 != 0 || g_cfg.walker ||
                       g_cfg.pegasos2 != 0 || g_cfg.sam460 != 0;
  CheckMenuItem(g_menu, kIdSlow, MF_BYCOMMAND | ((g_cfg.slow_ram && !no_slow) ? MF_CHECKED : MF_UNCHECKED));
  EnableMenuItem(g_menu, kIdSlow, MF_BYCOMMAND | (no_slow ? MF_GRAYED : MF_ENABLED));
  check_turbo_menu();
  sync_storage_menus();
  const bool is_a500_series = !g_cfg.a1000 && !g_cfg.a1500 && !g_cfg.a2000 && g_cfg.a2500 == 0 &&
                              !g_cfg.a600 && !g_cfg.a1200 && !g_cfg.cd32 && !g_cfg.cdtv &&
                              g_cfg.a3000 == 0 && g_cfg.a4000 == 0 && !g_cfg.walker &&
                              g_cfg.pegasos2 == 0 && g_cfg.sam460 == 0;
  const UINT gvp_en = is_a500_series ? MF_ENABLED : MF_GRAYED;
  for (int id : {kIdRam0, kIdRam2, kIdRam4, kIdRam8, kIdSideHd, kIdSideA530, kIdSideNone, kIdFpu, kIdPc286, kIdLoadBoot}) {
    EnableMenuItem(g_menu, id, MF_BYCOMMAND | gvp_en);
  }
  for (int i = 0; i < 4; ++i) EnableMenuItem(g_menu, kIdA530Clk + i, MF_BYCOMMAND | gvp_en);
  for (int i = 0; i < 5; ++i) EnableMenuItem(g_menu, kIdA530Ram + i, MF_BYCOMMAND | gvp_en);
  int id = kIdRam0;
  if (g_cfg.gvp_ram_mb == 2) id = kIdRam2;
  else if (g_cfg.gvp_ram_mb == 4) id = kIdRam4;
  else if (g_cfg.gvp_ram_mb == 8) id = kIdRam8;
  CheckMenuRadioItem(g_menu, kIdRam0, kIdRam8, id, MF_BYCOMMAND);
  int side_id = (!is_a500_series || g_cfg.side == 2)
                    ? kIdSideNone
                    : (g_cfg.side == 3 ? kIdSideA570 : (g_cfg.side == 1 ? kIdSideA530 : kIdSideHd));
  CheckMenuItem(g_menu, kIdSideHd, MF_BYCOMMAND | (side_id == kIdSideHd ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdSideA530, MF_BYCOMMAND | (side_id == kIdSideA530 ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdSideNone, MF_BYCOMMAND | (side_id == kIdSideNone ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdSideA570, MF_BYCOMMAND | (side_id == kIdSideA570 ? MF_CHECKED : MF_UNCHECKED));
  const bool a570_ok = is_a500_series;
  EnableMenuItem(g_menu, kIdSideA570, MF_BYCOMMAND | (a570_ok ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdA570Ram2MB, MF_BYCOMMAND | ((a570_ok && g_cfg.side == 3) ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdA570UtilDisk, MF_BYCOMMAND | ((a570_ok && g_cfg.side == 3) ? MF_ENABLED : MF_GRAYED));
  CheckMenuItem(g_menu, kIdA570Ram2MB,
                MF_BYCOMMAND | ((a570_ok && g_cfg.side == 3 && g_cfg.a570_ram_2mb) ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdFpu, MF_BYCOMMAND | ((is_a500_series && g_cfg.fpu) ? MF_CHECKED : MF_UNCHECKED));
  int a530_id = kIdA530Ram;
  if (g_cfg.a530_ram_mb == 1) a530_id = kIdA530Ram + 1;
  else if (g_cfg.a530_ram_mb == 2) a530_id = kIdA530Ram + 2;
  else if (g_cfg.a530_ram_mb == 4) a530_id = kIdA530Ram + 3;
  else if (g_cfg.a530_ram_mb == 8) a530_id = kIdA530Ram + 4;
  CheckMenuRadioItem(g_menu, kIdA530Ram, kIdA530Ram + 4, a530_id, MF_BYCOMMAND);

  UINT a600_en = g_cfg.a600 ? MF_ENABLED : MF_GRAYED;
  for (int i = 0; i < 4; ++i) EnableMenuItem(g_menu, kIdA600AccelNone + i, MF_BYCOMMAND | a600_en);
  for (int i = 0; i < 4; ++i) EnableMenuItem(g_menu, kIdA620Ram + i, MF_BYCOMMAND | a600_en);
  EnableMenuItem(g_menu, kIdA630Clk33, MF_BYCOMMAND | a600_en);
  EnableMenuItem(g_menu, kIdA630Clk50, MF_BYCOMMAND | a600_en);
  for (int i = 0; i < 4; ++i) EnableMenuItem(g_menu, kIdA630Ram + i, MF_BYCOMMAND | a600_en);

  int accel_id = !g_cfg.a600 ? kIdA600AccelNone
                 : (g_cfg.a600_accel == 1 ? kIdA600AccelA620
                    : (g_cfg.a600_accel == 2 ? kIdA600AccelA630
                       : (g_cfg.a600_accel == 3 ? kIdA600AccelViper080 : kIdA600AccelNone)));
  CheckMenuRadioItem(g_menu, kIdA600AccelNone, kIdA600AccelViper080, accel_id, MF_BYCOMMAND);

  int a620_id = kIdA620Ram + 2;
  if (g_cfg.a620_ram_mb == 1) a620_id = kIdA620Ram;
  else if (g_cfg.a620_ram_mb == 2) a620_id = kIdA620Ram + 1;
  else if (g_cfg.a620_ram_mb == 8) a620_id = kIdA620Ram + 3;
  CheckMenuRadioItem(g_menu, kIdA620Ram, kIdA620Ram + 3, a620_id, MF_BYCOMMAND);

  CheckMenuRadioItem(g_menu, kIdA630Clk33, kIdA630Clk50,
                     g_cfg.a630_mhz == 33 ? kIdA630Clk33 : kIdA630Clk50, MF_BYCOMMAND);

  int a630_id = kIdA630Ram;
  if (g_cfg.a630_ram_mb == 8) a630_id = kIdA630Ram + 1;
  else if (g_cfg.a630_ram_mb == 16) a630_id = kIdA630Ram + 2;
  else if (g_cfg.a630_ram_mb == 32) a630_id = kIdA630Ram + 3;
  CheckMenuRadioItem(g_menu, kIdA630Ram, kIdA630Ram + 3, a630_id, MF_BYCOMMAND);

  UINT a1200_en = g_cfg.a1200 ? MF_ENABLED : MF_GRAYED;
  for (int id = kIdA1200AccelNone; id <= kIdA1200VampRam128; ++id) {
    EnableMenuItem(g_menu, id, MF_BYCOMMAND | a1200_en);
  }
  for (int id = kIdA1200AccelBlizzPpc; id <= kIdManBlizzPpc; ++id) {
    EnableMenuItem(g_menu, id, MF_BYCOMMAND | a1200_en);
  }
  int a12_acc_id = (!g_cfg.a1200 || g_cfg.a1200_accel == 0) ? kIdA1200AccelNone
                   : (g_cfg.a1200_accel == 2 ? kIdA1200AccelBlizzPpc : kIdA1200AccelVampire080);
  CheckMenuItem(g_menu, kIdA1200AccelNone, MF_BYCOMMAND | (a12_acc_id == kIdA1200AccelNone ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdA1200AccelVampire080, MF_BYCOMMAND | (a12_acc_id == kIdA1200AccelVampire080 ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdA1200AccelBlizzPpc, MF_BYCOMMAND | (a12_acc_id == kIdA1200AccelBlizzPpc ? MF_CHECKED : MF_UNCHECKED));
  int a1200_vamp_ram_id = kIdA1200VampRam32;
  if (g_cfg.a1200_vampire_ram_mb <= 4) a1200_vamp_ram_id = kIdA1200VampRam4;
  else if (g_cfg.a1200_vampire_ram_mb == 8) a1200_vamp_ram_id = kIdA1200VampRam8;
  else if (g_cfg.a1200_vampire_ram_mb == 16) a1200_vamp_ram_id = kIdA1200VampRam16;
  else if (g_cfg.a1200_vampire_ram_mb == 64) a1200_vamp_ram_id = kIdA1200VampRam64;
  else if (g_cfg.a1200_vampire_ram_mb == 128) a1200_vamp_ram_id = kIdA1200VampRam128;
  else if (g_cfg.a1200_vampire_ram_mb >= 256) a1200_vamp_ram_id = kIdA1200VampRam256;
  for (int rid : {kIdA1200VampRam4, kIdA1200VampRam8, kIdA1200VampRam16, kIdA1200VampRam32,
                  kIdA1200VampRam64, kIdA1200VampRam128, kIdA1200VampRam256}) {
    CheckMenuItem(g_menu, rid, MF_BYCOMMAND | (rid == a1200_vamp_ram_id ? MF_CHECKED : MF_UNCHECKED));
  }
  CheckMenuRadioItem(g_menu, kIdBlizzPpc68kLC040, kIdBlizzPpc68k060,
                     kIdBlizzPpc68kLC040 + std::clamp(g_cfg.blizzppc_68k_type, 0, 2), MF_BYCOMMAND);
  int bppc_mhz_id = kIdBlizzPpc603e200;
  if (g_cfg.blizzppc_ppc_mhz <= 160) bppc_mhz_id = kIdBlizzPpc603e160;
  else if (g_cfg.blizzppc_ppc_mhz == 240) bppc_mhz_id = kIdBlizzPpc603e240;
  else if (g_cfg.blizzppc_ppc_mhz >= 250) bppc_mhz_id = kIdBlizzPpc603e250;
  CheckMenuRadioItem(g_menu, kIdBlizzPpc603e160, kIdBlizzPpc603e250, bppc_mhz_id, MF_BYCOMMAND);
  int b68k_mhz_id = kIdBlizzPpc68kMhz40;
  if (g_cfg.blizzppc_68k_mhz <= 25) b68k_mhz_id = kIdBlizzPpc68kMhz25;
  else if (g_cfg.blizzppc_68k_mhz == 33) b68k_mhz_id = kIdBlizzPpc68kMhz33;
  else if (g_cfg.blizzppc_68k_mhz == 50) b68k_mhz_id = kIdBlizzPpc68kMhz50;
  else if (g_cfg.blizzppc_68k_mhz == 60) b68k_mhz_id = kIdBlizzPpc68kMhz60;
  else if (g_cfg.blizzppc_68k_mhz >= 66) b68k_mhz_id = kIdBlizzPpc68kMhz66;
  CheckMenuRadioItem(g_menu, kIdBlizzPpc68kMhz25, kIdBlizzPpc68kMhz66, b68k_mhz_id, MF_BYCOMMAND);

  UINT cdtv_en = g_cfg.cdtv ? MF_ENABLED : MF_GRAYED;
  EnableMenuItem(g_menu, kIdCdtvFmv, MF_BYCOMMAND | cdtv_en);
  EnableMenuItem(g_menu, kIdCdtvExtFloppy, MF_BYCOMMAND | cdtv_en);
  EnableMenuItem(g_menu, kIdCdtvScsiEnable, MF_BYCOMMAND | cdtv_en);
  CheckMenuItem(g_menu, kIdCdtvFmv, MF_BYCOMMAND | ((g_cfg.cdtv && g_cfg.cdtv_fmv) ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdCdtvExtFloppy,
                MF_BYCOMMAND | ((g_cfg.cdtv && g_cfg.df0_enabled) ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdCdtvScsiEnable,
                MF_BYCOMMAND | ((g_cfg.cdtv && g_cfg.cdtv_scsi) ? MF_CHECKED : MF_UNCHECKED));

  UINT cd32_en = g_cfg.cd32 ? MF_ENABLED : MF_GRAYED;
  EnableMenuItem(g_menu, kIdCd32ExtFloppy, MF_BYCOMMAND | cd32_en);
  EnableMenuItem(g_menu, kIdCd32Fmv, MF_BYCOMMAND | cd32_en);
  CheckMenuItem(g_menu, kIdCd32ExtFloppy,
                MF_BYCOMMAND | ((g_cfg.cd32 && g_cfg.df0_enabled) ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdCd32Fmv,
                MF_BYCOMMAND | ((g_cfg.cd32 && g_cfg.cd32_fmv) ? MF_CHECKED : MF_UNCHECKED));

  // Commodore SCSI Controllers (A2090 / A2090A / A2090B / A2091 / A4091) & Video Encoders (A2031 / A520)
  const bool is_a2k_range = g_cfg.a1500 || g_cfg.a2000 || g_cfg.a2500 != 0;
  const bool is_a3k_a4k_range = g_cfg.a3000 != 0 || g_cfg.a4000 != 0;
  const bool scsi_box = is_a2k_range || is_a3k_a4k_range;
  EnableMenuItem(g_menu, kIdCbmScsiNone, MF_BYCOMMAND | (scsi_box ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdCbmScsiA2090, MF_BYCOMMAND | (scsi_box ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdCbmScsiA2090A, MF_BYCOMMAND | (scsi_box ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdCbmScsiA2090B, MF_BYCOMMAND | (is_a2k_range ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdCbmScsiA2091, MF_BYCOMMAND | (scsi_box ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdCbmScsiA4091, MF_BYCOMMAND | (is_a3k_a4k_range ? MF_ENABLED : MF_GRAYED));
  CheckMenuRadioItem(g_menu, kIdCbmScsiNone, kIdCbmScsiA4091,
                     kIdCbmScsiNone + std::clamp(g_cfg.commodore_scsi_ctrl, 0, 5), MF_BYCOMMAND);
  for (int id = kIdA2091Ram0; id <= kIdA2091Ram2048; ++id) {
    EnableMenuItem(g_menu, id, MF_BYCOMMAND | ((scsi_box && g_cfg.commodore_scsi_ctrl == 4) ? MF_ENABLED : MF_GRAYED));
  }
  int a2091_ram_id = (g_cfg.a2091_ram_kb == 0) ? kIdA2091Ram0
                   : (g_cfg.a2091_ram_kb == 512) ? kIdA2091Ram512
                   : (g_cfg.a2091_ram_kb == 1024) ? kIdA2091Ram1024 : kIdA2091Ram2048;
  CheckMenuRadioItem(g_menu, kIdA2091Ram0, kIdA2091Ram2048, a2091_ram_id, MF_BYCOMMAND);
  EnableMenuItem(g_menu, kIdA570ScsiEnable, MF_BYCOMMAND | ((a570_ok && g_cfg.side == 3) ? MF_ENABLED : MF_GRAYED));
  CheckMenuItem(g_menu, kIdA570ScsiEnable,
                MF_BYCOMMAND | ((a570_ok && g_cfg.side == 3 && g_cfg.a570_scsi) ? MF_CHECKED : MF_UNCHECKED));
  EnableMenuItem(g_menu, kIdA2031Video, MF_BYCOMMAND | (is_a2k_range ? MF_ENABLED : MF_GRAYED));
  CheckMenuItem(g_menu, kIdA2031Video, MF_BYCOMMAND | ((is_a2k_range && g_cfg.a2031_video) ? MF_CHECKED : MF_UNCHECKED));
  EnableMenuItem(g_menu, kIdA520Modulator, MF_BYCOMMAND | (is_a500_series ? MF_ENABLED : MF_GRAYED));
  CheckMenuItem(g_menu, kIdA520Modulator, MF_BYCOMMAND | ((is_a500_series && g_cfg.a520_modulator) ? MF_CHECKED : MF_UNCHECKED));

  // A600 A601 Trapdoor expansion
  for (int id : {kIdA601None, kIdA601_512, kIdA601_1024}) {
    EnableMenuItem(g_menu, id, MF_BYCOMMAND | a600_en);
  }
  int a601_id = (g_cfg.a601_kb == 512) ? kIdA601_512
                : ((g_cfg.a601_kb == 1024 || (g_cfg.a601_kb == 0 && g_cfg.slow_ram)) ? kIdA601_1024 : kIdA601None);
  CheckMenuRadioItem(g_menu, kIdA601None, kIdA601_1024, a601_id, MF_BYCOMMAND);

  // A1000 expansions
  UINT a1000_en = g_cfg.a1000 ? MF_ENABLED : MF_GRAYED;
  for (int id = kIdA1000_A1050; id <= kIdA1000FastGarg80; ++id) {
    EnableMenuItem(g_menu, id, MF_BYCOMMAND | a1000_en);
  }
  CheckMenuItem(g_menu, kIdA1000_A1050, MF_BYCOMMAND | ((g_cfg.a1000 && g_cfg.a1000_a1050) ? MF_CHECKED : MF_UNCHECKED));
  int a1k_fast_id = kIdA1000FastNone;
  if (g_cfg.a1000_fast_card == 1) a1k_fast_id = kIdA1000FastMicron;
  else if (g_cfg.a1000_fast_card == 2) {
    if (g_cfg.a1000_fast_kb == 1024) a1k_fast_id = kIdA1000FastGarg10;
    else if (g_cfg.a1000_fast_kb == 1536) a1k_fast_id = kIdA1000FastGarg15;
    else if (g_cfg.a1000_fast_kb == 4096) a1k_fast_id = kIdA1000FastGarg40;
    else if (g_cfg.a1000_fast_kb == 8192) a1k_fast_id = kIdA1000FastGarg80;
    else a1k_fast_id = kIdA1000FastGarg20;
  }
  CheckMenuRadioItem(g_menu, kIdA1000FastNone, kIdA1000FastGarg80, a1k_fast_id, MF_BYCOMMAND);

  // A500 trapdoor & Fast RAM / EXP-8000+ / 3-State A562 RTC expansions
  const bool is_a500_ocs = is_a500_series && !g_cfg.a500_plus;
  UINT a500_en = is_a500_ocs ? MF_ENABLED : MF_GRAYED;
  for (int id = kIdA500TrapNone; id <= kIdA500A562Rtc; ++id) {
    EnableMenuItem(g_menu, id, MF_BYCOMMAND | a500_en);
  }
  CheckMenuItem(g_menu, kIdA500A562Rtc,
                MF_BYCOMMAND | ((is_a500_ocs && g_cfg.a500_a562_rtc) ? MF_CHECKED : MF_UNCHECKED));
  int a500_trap_id = (!g_cfg.slow_ram || g_cfg.a500_trapdoor == 0) ? kIdA500TrapNone
                     : (g_cfg.a500_trapdoor == 2 ? kIdA500TrapA501P
                        : (g_cfg.a500_trapdoor == 3 ? kIdA500TrapMTec2M : kIdA500TrapA501));
  CheckMenuRadioItem(g_menu, kIdA500TrapNone, kIdA500TrapMTec2M, a500_trap_id, MF_BYCOMMAND);
  int a500_fast_id = kIdA500FastNone;
  if (g_cfg.a500_fast_card == 1) a500_fast_id = kIdA500FastMicron;
  else if (g_cfg.a500_fast_card == 2) {
    a500_fast_id = (g_cfg.exp8000_ram_mb == 8) ? kIdA500FastExp8
                   : (g_cfg.exp8000_ram_mb == 4 ? kIdA500FastExp4 : kIdA500FastExp2);
  }
  CheckMenuRadioItem(g_menu, kIdA500FastNone, kIdA500FastExp8, a500_fast_id, MF_BYCOMMAND);
  CheckMenuRadioItem(g_menu, kIdExp8000Cpu00, kIdExp8000Cpu10,
                     g_cfg.exp8000_68010 ? kIdExp8000Cpu10 : kIdExp8000Cpu00, MF_BYCOMMAND);
  int exp_fpu_id = (g_cfg.exp8000_fpu_mhz == 25) ? kIdExp8000Fpu25
                   : (g_cfg.exp8000_fpu_mhz == 16 ? kIdExp8000Fpu16
                      : (g_cfg.exp8000_fpu_mhz == 12 ? kIdExp8000Fpu12 : kIdExp8000FpuNone));
  CheckMenuRadioItem(g_menu, kIdExp8000FpuNone, kIdExp8000Fpu25, exp_fpu_id, MF_BYCOMMAND);

  // Zorro II RAM & A2232 Serial (A1500 / A2000 / A2500 / A3000)
  const bool z2_box = g_cfg.a1500 || g_cfg.a2000 || g_cfg.a2500 != 0 || g_cfg.a3000 != 0;
  UINT z2_en = z2_box ? MF_ENABLED : MF_GRAYED;
  for (int id = kIdZ2RamNone; id <= kIdA2232Disk; ++id) {
    EnableMenuItem(g_menu, id, MF_BYCOMMAND | z2_en);
  }
  if (g_cfg.a3000 != 0) EnableMenuItem(g_menu, kIdZ2RamA2052, MF_BYCOMMAND | MF_GRAYED);
  int z2_id = kIdZ2RamNone;
  if (g_cfg.zorro2_ram_card == 1) z2_id = kIdZ2RamA2052;
  else if (g_cfg.zorro2_ram_card == 2) {
    z2_id = (g_cfg.zorro2_ram_mb == 8) ? kIdZ2RamA2058_8
            : (g_cfg.zorro2_ram_mb == 4 ? kIdZ2RamA2058_4 : kIdZ2RamA2058_2);
  }
  CheckMenuRadioItem(g_menu, kIdZ2RamNone, kIdZ2RamA2058_8, z2_id, MF_BYCOMMAND);
  CheckMenuItem(g_menu, kIdA2232Enable, MF_BYCOMMAND | ((z2_box && g_cfg.a2232) ? MF_CHECKED : MF_UNCHECKED));

  // A3000-only CPU Accelerators
  UINT a3k_acc_en = (g_cfg.a3000 != 0) ? MF_ENABLED : MF_GRAYED;
  for (int id = kIdA3kAccNone; id <= kIdA3kDiskA3640; ++id) {
    EnableMenuItem(g_menu, id, MF_BYCOMMAND | a3k_acc_en);
  }
  CheckMenuRadioItem(g_menu, kIdA3kAccNone, kIdA3kAccCsPpc,
                     kIdA3kAccNone + std::clamp(g_cfg.a3000_accel, 0, 9), MF_BYCOMMAND);
  int a3k_mhz_id = kIdA3kAccMhz28;
  if (g_cfg.a3000_accel_mhz == 25) a3k_mhz_id = kIdA3kAccMhz25;
  else if (g_cfg.a3000_accel_mhz == 33) a3k_mhz_id = kIdA3kAccMhz33;
  else if (g_cfg.a3000_accel_mhz == 40) a3k_mhz_id = kIdA3kAccMhz40;
  else if (g_cfg.a3000_accel_mhz == 50) a3k_mhz_id = kIdA3kAccMhz50;
  else if (g_cfg.a3000_accel_mhz == 60) a3k_mhz_id = kIdA3kAccMhz60;
  else if (g_cfg.a3000_accel_mhz >= 66) a3k_mhz_id = kIdA3kAccMhz66;
  CheckMenuRadioItem(g_menu, kIdA3kAccMhz25, kIdA3kAccMhz66, a3k_mhz_id, MF_BYCOMMAND);
  int a3k_ram_id = kIdA3kAccRam4;
  if (g_cfg.a3000_accel_ram_mb == 0) a3k_ram_id = kIdA3kAccRam0;
  else if (g_cfg.a3000_accel_ram_mb == 1) a3k_ram_id = kIdA3kAccRam1;
  else if (g_cfg.a3000_accel_ram_mb == 2) a3k_ram_id = kIdA3kAccRam2;
  else if (g_cfg.a3000_accel_ram_mb == 8) a3k_ram_id = kIdA3kAccRam8;
  else if (g_cfg.a3000_accel_ram_mb == 16) a3k_ram_id = kIdA3kAccRam16;
  else if (g_cfg.a3000_accel_ram_mb == 32) a3k_ram_id = kIdA3kAccRam32;
  else if (g_cfg.a3000_accel_ram_mb == 64) a3k_ram_id = kIdA3kAccRam64;
  else if (g_cfg.a3000_accel_ram_mb >= 128) a3k_ram_id = kIdA3kAccRam128;
  CheckMenuRadioItem(g_menu, kIdA3kAccRam0, kIdA3kAccRam128, a3k_ram_id, MF_BYCOMMAND);

  // A4000-range CPU Accelerators & RAM
  UINT a4k_acc_en = (g_cfg.a4000 != 0) ? MF_ENABLED : MF_GRAYED;
  for (int id = kIdA4kAccNone; id <= kIdA4kAccCsPpc; ++id) {
    EnableMenuItem(g_menu, id, MF_BYCOMMAND | a4k_acc_en);
  }
  for (int id = kIdA4kAccRam0; id <= kIdA4kAccRam128; ++id) {
    EnableMenuItem(g_menu, id, MF_BYCOMMAND | a4k_acc_en);
  }
  for (int id = kIdA4kAccMhz25; id <= kIdA4kAccMhz66; ++id) {
    EnableMenuItem(g_menu, id, MF_BYCOMMAND | a4k_acc_en);
  }
  for (int id = kIdA4kFast2; id <= kIdA4kFast16; ++id) {
    EnableMenuItem(g_menu, id, MF_BYCOMMAND | a4k_acc_en);
  }
  CheckMenuRadioItem(g_menu, kIdA4kAccNone, kIdA4kAccCsPpc,
                     kIdA4kAccNone + (g_cfg.a4000 != 0 ? std::clamp(g_cfg.a4000_accel, 0, 11) : 0),
                     MF_BYCOMMAND);
  int a4k_acc_ram_id = kIdA4kAccRam32;
  if (g_cfg.a4000_accel_ram_mb == 0) a4k_acc_ram_id = kIdA4kAccRam0;
  else if (g_cfg.a4000_accel_ram_mb == 1) a4k_acc_ram_id = kIdA4kAccRam1;
  else if (g_cfg.a4000_accel_ram_mb == 2) a4k_acc_ram_id = kIdA4kAccRam2;
  else if (g_cfg.a4000_accel_ram_mb == 4) a4k_acc_ram_id = kIdA4kAccRam4;
  else if (g_cfg.a4000_accel_ram_mb == 8) a4k_acc_ram_id = kIdA4kAccRam8;
  else if (g_cfg.a4000_accel_ram_mb == 16) a4k_acc_ram_id = kIdA4kAccRam16;
  else if (g_cfg.a4000_accel_ram_mb == 64) a4k_acc_ram_id = kIdA4kAccRam64;
  else if (g_cfg.a4000_accel_ram_mb >= 128) a4k_acc_ram_id = kIdA4kAccRam128;
  CheckMenuRadioItem(g_menu, kIdA4kAccRam0, kIdA4kAccRam128, a4k_acc_ram_id, MF_BYCOMMAND);
  int a4k_mhz_id = kIdA4kAccMhz50;
  if (g_cfg.a4000_accel_mhz == 25) a4k_mhz_id = kIdA4kAccMhz25;
  else if (g_cfg.a4000_accel_mhz == 28) a4k_mhz_id = kIdA4kAccMhz28;
  else if (g_cfg.a4000_accel_mhz == 33) a4k_mhz_id = kIdA4kAccMhz33;
  else if (g_cfg.a4000_accel_mhz == 40) a4k_mhz_id = kIdA4kAccMhz40;
  else if (g_cfg.a4000_accel_mhz == 60) a4k_mhz_id = kIdA4kAccMhz60;
  else if (g_cfg.a4000_accel_mhz >= 66) a4k_mhz_id = kIdA4kAccMhz66;
  CheckMenuRadioItem(g_menu, kIdA4kAccMhz25, kIdA4kAccMhz66, a4k_mhz_id, MF_BYCOMMAND);
  int a4k_fast_id = kIdA4kFast16;
  if (g_cfg.a4000_ram_mb <= 2) a4k_fast_id = kIdA4kFast2;
  else if (g_cfg.a4000_ram_mb == 4) a4k_fast_id = kIdA4kFast4;
  else if (g_cfg.a4000_ram_mb == 8) a4k_fast_id = kIdA4kFast8;
  CheckMenuRadioItem(g_menu, kIdA4kFast2, kIdA4kFast16, a4k_fast_id, MF_BYCOMMAND);

  // Shared A3000 / A4000 CyberStorm, GVP 4060, PowerPC 604e, CyberVision PPC & SCSI options
  const bool a3k_or_a4k = (g_cfg.a3000 != 0 || g_cfg.a4000 != 0);
  const UINT a34_en = a3k_or_a4k ? MF_ENABLED : MF_GRAYED;
  for (int id = kIdCsCpu040; id <= kIdMkScsiHdf500; ++id) {
    EnableMenuItem(g_menu, id, MF_BYCOMMAND | a34_en);
  }
  CheckMenuRadioItem(g_menu, kIdCsCpu040, kIdCsCpu060,
                     g_cfg.cstorm_68k_type == 0 ? kIdCsCpu040 : kIdCsCpu060, MF_BYCOMMAND);
  int ppc_mhz_id = kIdPpcMhz200;
  if (g_cfg.ppc_mhz <= 150) ppc_mhz_id = kIdPpcMhz150;
  else if (g_cfg.ppc_mhz == 180) ppc_mhz_id = kIdPpcMhz180;
  else if (g_cfg.ppc_mhz >= 233) ppc_mhz_id = kIdPpcMhz233;
  CheckMenuRadioItem(g_menu, kIdPpcMhz150, kIdPpcMhz233, ppc_mhz_id, MF_BYCOMMAND);
  const bool cvppc_ok = (g_cfg.a3000 != 0 && (g_cfg.a3000_accel == 8 || g_cfg.a3000_accel == 9)) ||
                        (g_cfg.a4000 != 0 && (g_cfg.a4000_accel == 10 || g_cfg.a4000_accel == 11));
  EnableMenuItem(g_menu, kIdCvPpcEnable, MF_BYCOMMAND | (cvppc_ok ? MF_ENABLED : MF_GRAYED));
  CheckMenuItem(g_menu, kIdCvPpcEnable,
                MF_BYCOMMAND | ((cvppc_ok && g_cfg.cybervision_ppc) ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdAccelScsiEnable,
                MF_BYCOMMAND | ((a3k_or_a4k && g_cfg.accel_scsi_enabled) ? MF_CHECKED : MF_UNCHECKED));
  EnableMenuItem(g_menu, kIdScsiHd0Detach,
                 MF_BYCOMMAND | ((a3k_or_a4k && !g_cfg.scsi_hd0.empty()) ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdScsiHd1Detach,
                 MF_BYCOMMAND | ((a3k_or_a4k && !g_cfg.scsi_hd1.empty()) ? MF_ENABLED : MF_GRAYED));
  CheckMenuItem(g_menu, kIdScsiHdRo, MF_BYCOMMAND | (g_cfg.scsi_hd0_ro ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdScsiHdRo + 1, MF_BYCOMMAND | (g_cfg.scsi_hd1_ro ? MF_CHECKED : MF_UNCHECKED));

  const bool mmu_avail = (g_cfg.a600 && (g_cfg.a600_accel == 2 || g_cfg.a600_accel == 3)) ||
                         (g_cfg.a1200 && g_cfg.a1200_accel == 1) || g_cfg.a3000 != 0 || g_cfg.a4000 != 0 ||
                         (g_cfg.a2500 != 0 && g_cfg.a2500_cpu == 1);
  UINT mmu_en = mmu_avail ? MF_ENABLED : MF_GRAYED;
  EnableMenuItem(g_menu, kIdMmuMapRom, MF_BYCOMMAND | mmu_en);
  CheckMenuItem(g_menu, kIdMmuMapRom,
                MF_BYCOMMAND | ((mmu_avail && g_cfg.mmu_maprom) ? MF_CHECKED : MF_UNCHECKED));

  const bool gayle_ok = g_cfg.a600 || g_cfg.a1200;
  bool ram_blocks_pcmcia = false;
  if (const auto* rinf = a500::RamCard::card_info(g_cfg.ram_card)) {
    uint32_t rkb = g_cfg.ram_card_kb > 0 ? g_cfg.ram_card_kb : rinf->default_kb;
    if (rinf->pcmcia_limit_kb > 0 && !g_cfg.ram_card_pcmcia_ok && rkb > rinf->pcmcia_limit_kb) {
      ram_blocks_pcmcia = true;
    }
  }
  bool pcmcia_ok = gayle_ok && g_cfg.gvp_ram_mb <= 4 &&
                   !(g_cfg.a600 && g_cfg.a600_accel == 1 && g_cfg.a620_ram_mb > 4) && !ram_blocks_pcmcia;
  EnableMenuItem(g_menu, kIdPcmciaNone, MF_BYCOMMAND | (gayle_ok ? MF_ENABLED : MF_GRAYED));
  for (int id = kIdPcmciaSram1; id <= kIdPcmciaFlashFile; ++id) {
    EnableMenuItem(g_menu, id, MF_BYCOMMAND | (pcmcia_ok ? MF_ENABLED : MF_GRAYED));
  }
  int p_id = kIdPcmciaNone;
  if (g_cfg.pcmcia_type == 1) {
    p_id = (g_cfg.pcmcia_size_mb == 4) ? kIdPcmciaSram4 : (g_cfg.pcmcia_size_mb == 1 ? kIdPcmciaSram1 : kIdPcmciaSram2);
  } else if (g_cfg.pcmcia_type == 2) {
    p_id = (g_cfg.pcmcia_size_mb == 4) ? kIdPcmciaFlash4
                                       : (g_cfg.pcmcia_size_mb == 1 ? kIdPcmciaFlash1 : kIdPcmciaFlash2);
  } else if (g_cfg.pcmcia_type == 3) {
    p_id = kIdPcmciaWifi;
  }
  CheckMenuRadioItem(g_menu, kIdPcmciaNone, kIdPcmciaWifi, p_id, MF_BYCOMMAND);

  UINT a3k_en = (g_cfg.a3000 != 0) ? MF_ENABLED : MF_GRAYED;
  for (int id : {kIdA3000Clk16, kIdA3000Clk25, kIdA3000Clk33, kIdA3000Chip1, kIdA3000Chip2,
                 kIdA3000Fast2, kIdA3000Fast4, kIdA3000Fast8, kIdA3000Fast16,
                 kIdA3000Z3_0, kIdA3000Z3_8, kIdA3000Z3_16, kIdA3000Z3_32, kIdA3000Z3_64,
                 kIdAmberFlicker, kIdA3000Tiga, kIdA3000TapeFile}) {
    EnableMenuItem(g_menu, id, MF_BYCOMMAND | a3k_en);
  }
  EnableMenuItem(g_menu, kIdA3000TapeFile, MF_BYCOMMAND | ((g_cfg.a3000 != 0 || g_cfg.a2500 == 3) ? MF_ENABLED : MF_GRAYED));
  const UINT mo_en = (g_cfg.a3000 != 0 || g_cfg.a2500 != 0 || g_cfg.a2090) ? MF_ENABLED : MF_GRAYED;
  EnableMenuItem(g_menu, kIdMoAttach, MF_BYCOMMAND | mo_en);
  EnableMenuItem(g_menu, kIdMoEject, MF_BYCOMMAND | ((mo_en == MF_ENABLED && !g_cfg.mo_path.empty()) ? MF_ENABLED : MF_GRAYED));
  CheckMenuItem(g_menu, kIdA3000Clk16, MF_BYCOMMAND | (g_cfg.a3000_mhz == 16 ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdA3000Clk25, MF_BYCOMMAND | (g_cfg.a3000_mhz == 25 ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdA3000Clk33, MF_BYCOMMAND | (g_cfg.a3000_mhz == 33 ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdA3000Chip1, MF_BYCOMMAND | (g_cfg.a3000_chip_mb == 1 ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdA3000Chip2, MF_BYCOMMAND | (g_cfg.a3000_chip_mb != 1 ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdA3000Fast2, MF_BYCOMMAND | (g_cfg.a3000_ram_mb == 2 ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdA3000Fast4, MF_BYCOMMAND | (g_cfg.a3000_ram_mb == 4 ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdA3000Fast8, MF_BYCOMMAND | (g_cfg.a3000_ram_mb == 8 ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdA3000Fast16, MF_BYCOMMAND | (g_cfg.a3000_ram_mb >= 16 ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdA3000Z3_0, MF_BYCOMMAND | (g_cfg.z3_ram_mb == 0 ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdA3000Z3_8, MF_BYCOMMAND | (g_cfg.z3_ram_mb == 8 ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdA3000Z3_16, MF_BYCOMMAND | (g_cfg.z3_ram_mb == 16 ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdA3000Z3_32, MF_BYCOMMAND | (g_cfg.z3_ram_mb == 32 ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdA3000Z3_64, MF_BYCOMMAND | (g_cfg.z3_ram_mb == 64 ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdAmberFlicker, MF_BYCOMMAND | ((g_cfg.a3000 != 0 && g_cfg.amber) ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdHdFloppy, MF_BYCOMMAND | (g_cfg.hd_floppy ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdA3000Tiga, MF_BYCOMMAND | ((g_cfg.a3000 != 0 && g_cfg.tiga) ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuRadioItem(g_menu, kIdCpu7, kIdCpuJitMax,
                     g_cfg.cpu_mhz == a500::Config::kJitMax  ? kIdCpuJitMax
                     : g_cfg.cpu_mhz == a500::Config::kJit66 ? kIdCpuJit66
                     : g_cfg.cpu_mhz >= 28                   ? kIdCpu28
                     : g_cfg.cpu_mhz >= 14                   ? kIdCpu14
                                                             : kIdCpu7,
                     MF_BYCOMMAND);
  CheckMenuRadioItem(g_menu, kIdCpuOvrAuto, kIdCpuOvrLast,
                     kIdCpuOvrAuto + std::clamp(g_cfg.cpu_override, 0, 14), MF_BYCOMMAND);
  CheckMenuRadioItem(g_menu, kIdFpuOvrAuto, kIdFpuOvrLast,
                     kIdFpuOvrAuto + std::clamp(g_cfg.fpu_override, 0, 4), MF_BYCOMMAND);
  CheckMenuRadioItem(g_menu, kIdMmuOvrAuto, kIdMmuOvrLast,
                     kIdMmuOvrAuto + std::clamp(g_cfg.mmu_override, 0, 5), MF_BYCOMMAND);
  for (int i = 0; i < a500::kCpuChoices; ++i) {
    CheckMenuItem(g_menu, kIdCpuChoice + i,
                  MF_BYCOMMAND | (i == static_cast<int>(a500::cpu_choice(g_cfg)) ? MF_CHECKED : MF_UNCHECKED));
  }

  // Core Chipset Versions (Agnus/Alice, Denise/Lisa, Paula, Gary/Fat Gary/Gayle/Akiko/Walker Toni FPGA, Ramsey, DMAC, Buster):
  // Enable relevant historical chip versions for the currently active Amiga model family.
  const bool is_aga_box = g_cfg.a1200 || g_cfg.cd32 || (g_cfg.a4000 != 0) || g_cfg.walker;
  const bool is_ocs_ecs_box = !is_aga_box;
  const bool is_thin_agnus_box = g_cfg.a1000 || g_cfg.a2000 || g_cfg.a1500;
  const bool is_fat_agnus_box = is_ocs_ecs_box;
  const bool is_a3k_a4k_box = (g_cfg.a3000 != 0) || (g_cfg.a4000 != 0);
  const bool is_z2_or_z3_box = g_cfg.a1500 || g_cfg.a2000 || g_cfg.a2500 != 0 || is_a3k_a4k_box ||
                               cfg_provides_z2(g_cfg) || cfg_provides_z3(g_cfg);

  // Amiga Walker [PROTOTYPE] Options (33/40 MHz 68030, 68882 FPU, Toni Dual-SIMM Fast RAM 0..96 MB)
  const UINT walker_en = g_cfg.walker ? MF_ENABLED : MF_GRAYED;
  for (int id = kIdWalkerCpu33; id <= kIdWalkerMountWb0; ++id) {
    EnableMenuItem(g_menu, id, MF_BYCOMMAND | walker_en);
  }
  CheckMenuRadioItem(g_menu, kIdWalkerCpu33, kIdWalkerCpu40,
                     (g_cfg.walker_cpu_mhz >= 40) ? kIdWalkerCpu40 : kIdWalkerCpu33, MF_BYCOMMAND);
  CheckMenuItem(g_menu, kIdWalkerFpu,
                MF_BYCOMMAND | ((g_cfg.walker && g_cfg.walker_fpu) ? MF_CHECKED : MF_UNCHECKED));
  int wram_id = kIdWalkerRam8;
  if (g_cfg.walker_ram_mb <= 0) wram_id = kIdWalkerRam0;
  else if (g_cfg.walker_ram_mb <= 4) wram_id = kIdWalkerRam4;
  else if (g_cfg.walker_ram_mb <= 8) wram_id = kIdWalkerRam8;
  else if (g_cfg.walker_ram_mb <= 16) wram_id = kIdWalkerRam16;
  else if (g_cfg.walker_ram_mb <= 32) wram_id = kIdWalkerRam32;
  else if (g_cfg.walker_ram_mb <= 64) wram_id = kIdWalkerRam64;
  else wram_id = kIdWalkerRam96;
  CheckMenuRadioItem(g_menu, kIdWalkerRam0, kIdWalkerRam96, wram_id, MF_BYCOMMAND);

  // Agnus / Alice (0..11)
  EnableMenuItem(g_menu, kIdAgnusBase + 0, MF_BYCOMMAND | MF_ENABLED);
  for (int i = 1; i <= 2; ++i) {
    EnableMenuItem(g_menu, kIdAgnusBase + i, MF_BYCOMMAND | (is_thin_agnus_box ? MF_ENABLED : MF_GRAYED));
  }
  for (int i = 3; i <= 8; ++i) {
    EnableMenuItem(g_menu, kIdAgnusBase + i, MF_BYCOMMAND | (is_fat_agnus_box ? MF_ENABLED : MF_GRAYED));
  }
  for (int i = 9; i <= 10; ++i) {
    EnableMenuItem(g_menu, kIdAgnusBase + i, MF_BYCOMMAND | (is_aga_box ? MF_ENABLED : MF_GRAYED));
  }
  EnableMenuItem(g_menu, kIdAgnusBase + 11, MF_BYCOMMAND | MF_ENABLED);  // Apollo SAGA Alice available on all models
  CheckMenuRadioItem(g_menu, kIdAgnusBase, kIdAgnusLast,
                     kIdAgnusBase + std::clamp(g_cfg.agnus_model, 0, 11), MF_BYCOMMAND);

  // Denise / Super Denise / Lisa (0..6)
  EnableMenuItem(g_menu, kIdDeniseBase + 0, MF_BYCOMMAND | MF_ENABLED);
  EnableMenuItem(g_menu, kIdDeniseBase + 1, MF_BYCOMMAND | (g_cfg.a1000 ? MF_ENABLED : MF_GRAYED));
  for (int i = 2; i <= 4; ++i) {
    EnableMenuItem(g_menu, kIdDeniseBase + i, MF_BYCOMMAND | (is_ocs_ecs_box ? MF_ENABLED : MF_GRAYED));
  }
  EnableMenuItem(g_menu, kIdDeniseBase + 5, MF_BYCOMMAND | (is_aga_box ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdDeniseBase + 6, MF_BYCOMMAND | MF_ENABLED);  // Apollo SAGA Lisa
  CheckMenuRadioItem(g_menu, kIdDeniseBase, kIdDeniseLast,
                     kIdDeniseBase + std::clamp(g_cfg.denise_model, 0, 6), MF_BYCOMMAND);

  // Paula (0..4)
  EnableMenuItem(g_menu, kIdPaulaBase + 0, MF_BYCOMMAND | MF_ENABLED);
  EnableMenuItem(g_menu, kIdPaulaBase + 1, MF_BYCOMMAND | ((g_cfg.a1000 || is_a500_series || g_cfg.a2000) ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdPaulaBase + 2, MF_BYCOMMAND | (is_ocs_ecs_box ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdPaulaBase + 3, MF_BYCOMMAND | ((g_cfg.a600 || is_aga_box) ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdPaulaBase + 4, MF_BYCOMMAND | MF_ENABLED);  // Apollo SAGA Paula (ARNE 16-Bit)
  CheckMenuRadioItem(g_menu, kIdPaulaBase, kIdPaulaLast,
                     kIdPaulaBase + std::clamp(g_cfg.paula_model, 0, 4), MF_BYCOMMAND);

  // System Bus / I/O Decode Chip: Gary / Fat Gary / Gayle / Akiko / Walker Toni FPGA (0..7)
  EnableMenuItem(g_menu, kIdGaryBase + 0, MF_BYCOMMAND | MF_ENABLED);
  EnableMenuItem(g_menu, kIdGaryBase + 1, MF_BYCOMMAND | (g_cfg.a1000 ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdGaryBase + 2, MF_BYCOMMAND | ((is_a500_series || g_cfg.a1500 || g_cfg.a2000 || g_cfg.a2500 != 0 || g_cfg.cdtv) ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdGaryBase + 3, MF_BYCOMMAND | (is_a3k_a4k_box ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdGaryBase + 4, MF_BYCOMMAND | ((g_cfg.a600 || g_cfg.a1200) ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdGaryBase + 5, MF_BYCOMMAND | ((g_cfg.a600 || g_cfg.a1200) ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdGaryBase + 6, MF_BYCOMMAND | (g_cfg.cd32 ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdGaryBase + 7, MF_BYCOMMAND | (g_cfg.walker ? MF_ENABLED : MF_GRAYED));
  CheckMenuRadioItem(g_menu, kIdGaryBase, kIdGaryLast,
                     kIdGaryBase + std::clamp(g_cfg.gary_model, 0, 7), MF_BYCOMMAND);

  // Ramsey 32-Bit Memory Controller (0..2, A3000 / A4000)
  for (int i = 0; i <= 2; ++i) {
    EnableMenuItem(g_menu, kIdRamseyBase + i, MF_BYCOMMAND | (is_a3k_a4k_box ? MF_ENABLED : MF_GRAYED));
  }
  CheckMenuRadioItem(g_menu, kIdRamseyBase, kIdRamseyLast,
                     kIdRamseyBase + std::clamp(g_cfg.ramsey_model, 0, 2), MF_BYCOMMAND);

  // DMAC / Super DMAC (0..3)
  EnableMenuItem(g_menu, kIdDmacBase + 0, MF_BYCOMMAND | MF_ENABLED);
  EnableMenuItem(g_menu, kIdDmacBase + 1, MF_BYCOMMAND | ((is_a500_series || g_cfg.a1500 || g_cfg.a2000 || g_cfg.a2500 != 0 || g_cfg.cdtv) ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdDmacBase + 2, MF_BYCOMMAND | (is_a3k_a4k_box ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdDmacBase + 3, MF_BYCOMMAND | (is_a3k_a4k_box ? MF_ENABLED : MF_GRAYED));
  CheckMenuRadioItem(g_menu, kIdDmacBase, kIdDmacLast,
                     kIdDmacBase + std::clamp(g_cfg.dmac_model, 0, 3), MF_BYCOMMAND);

  // Buster / Super Buster Zorro II/III Bus Arbiter (0..4)
  EnableMenuItem(g_menu, kIdBusterBase + 0, MF_BYCOMMAND | MF_ENABLED);
  EnableMenuItem(g_menu, kIdBusterBase + 1, MF_BYCOMMAND | (is_z2_or_z3_box ? MF_ENABLED : MF_GRAYED));
  for (int i = 2; i <= 4; ++i) {
    EnableMenuItem(g_menu, kIdBusterBase + i, MF_BYCOMMAND | ((is_a3k_a4k_box || cfg_provides_z3(g_cfg)) ? MF_ENABLED : MF_GRAYED));
  }
  CheckMenuRadioItem(g_menu, kIdBusterBase, kIdBusterLast,
                     kIdBusterBase + std::clamp(g_cfg.buster_model, 0, 4), MF_BYCOMMAND);

  // Retargetable Graphics (RTG) Cards (all 34 cards incl. Apollo Vampire V4 SAGA, PiStorm VideoCore IV, MNT ZZ9000, & 3dfx Voodoo PCI)
  const bool rtg_z2_box = cfg_provides_z2(g_cfg);
  const bool rtg_z3_box = cfg_provides_z3(g_cfg);
  const bool rtg_pci_box = cfg_provides_pci(g_cfg);
  if (!a500::RtgCard::is_compatible(g_cfg.rtg_card, g_cfg.a600, g_cfg.a1200 || g_cfg.walker, rtg_z2_box,
                                    rtg_z3_box || (rtg_pci_box && a500::Machine::is_voodoo_rtg_card(g_cfg.rtg_card)),
                                    is_a500_series)) {
    g_cfg.rtg_card = 0;
  }
  EnableMenuItem(g_menu, kIdRtgCardNone, MF_BYCOMMAND | MF_ENABLED);
  CheckMenuItem(g_menu, kIdRtgCardNone, MF_BYCOMMAND | (g_cfg.rtg_card == 0 ? MF_CHECKED : MF_UNCHECKED));
  for (int cid = 1; cid <= a500::RtgCard::kCardCount; ++cid) {
    const bool ok = a500::RtgCard::is_compatible(cid, g_cfg.a600, g_cfg.a1200 || g_cfg.walker, rtg_z2_box,
                                                 rtg_z3_box || (rtg_pci_box && a500::Machine::is_voodoo_rtg_card(cid)),
                                                 is_a500_series);
    EnableMenuItem(g_menu, kIdRtgCardNone + cid, MF_BYCOMMAND | (ok ? MF_ENABLED : MF_GRAYED));
    CheckMenuItem(g_menu, kIdRtgCardNone + cid,
                  MF_BYCOMMAND | ((ok && g_cfg.rtg_card == cid) ? MF_CHECKED : MF_UNCHECKED));
  }
  check_video_menu();
  const auto* rtg_inf = a500::RtgCard::card_info(g_cfg.rtg_card);
  const bool has_rtg = (rtg_inf != nullptr);
  EnableMenuItem(g_menu, kIdRtgVramDef, MF_BYCOMMAND | (has_rtg ? MF_ENABLED : MF_GRAYED));
  const int vram_opts[7] = {1, 2, 4, 8, 16, 32, 64};
  for (int i = 0; i < 7; ++i) {
    bool vok = has_rtg && vram_opts[i] <= rtg_inf->max_vram_mb;
    EnableMenuItem(g_menu, kIdRtgVram1 + i, MF_BYCOMMAND | (vok ? MF_ENABLED : MF_GRAYED));
  }
  int rtg_vram_id = kIdRtgVramDef;
  if (g_cfg.rtg_vram_mb == 1) rtg_vram_id = kIdRtgVram1;
  else if (g_cfg.rtg_vram_mb == 2) rtg_vram_id = kIdRtgVram2;
  else if (g_cfg.rtg_vram_mb == 4) rtg_vram_id = kIdRtgVram4;
  else if (g_cfg.rtg_vram_mb == 8) rtg_vram_id = kIdRtgVram8;
  else if (g_cfg.rtg_vram_mb == 16) rtg_vram_id = kIdRtgVram16;
  else if (g_cfg.rtg_vram_mb == 32) rtg_vram_id = kIdRtgVram32;
  else if (g_cfg.rtg_vram_mb >= 64) rtg_vram_id = kIdRtgVram64;
  CheckMenuRadioItem(g_menu, kIdRtgVramDef, kIdRtgVram64, rtg_vram_id, MF_BYCOMMAND);
  EnableMenuItem(g_menu, kIdRtgInsertDrv0, MF_BYCOMMAND | (has_rtg ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdRtgInsertDrv1,
                 MF_BYCOMMAND | ((has_rtg && !g_cfg.cdtv && !g_cfg.cd32) ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdRtgViewManual, MF_BYCOMMAND | (has_rtg ? MF_ENABLED : MF_GRAYED));
  const bool has_pdf = has_rtg && rtg_inf->manual_pdf && rtg_inf->manual_pdf[0] != '\0';
  EnableMenuItem(g_menu, kIdRtgViewPdf, MF_BYCOMMAND | (has_pdf ? MF_ENABLED : MF_GRAYED));

  // Network Cards (all 29 cards from https://amiga.resource.cx/dir/net):
  // dynamically enable compatible cards and grey out non-compatible cards for the current model
  if (!a500::NetworkCard::is_compatible(g_cfg.net_card, is_a500_series, g_cfg.a600, g_cfg.a1200, rtg_z2_box, rtg_z3_box)) {
    g_cfg.net_card = 0;
  }
  EnableMenuItem(g_menu, kIdNetCardNone, MF_BYCOMMAND | MF_ENABLED);
  CheckMenuItem(g_menu, kIdNetCardNone, MF_BYCOMMAND | (g_cfg.net_card == 0 ? MF_CHECKED : MF_UNCHECKED));
  EnableMenuItem(g_menu, kIdBsdSocket, MF_BYCOMMAND | MF_ENABLED);
  const UINT bsd_chk = MF_BYCOMMAND | (g_cfg.bsdsocket ? MF_CHECKED : MF_UNCHECKED);
  CheckMenuItem(g_menu, kIdBsdSocket, bsd_chk);
  for (int i = 0, n = GetMenuItemCount(g_menu); i < n; ++i) {
    if (HMENU sub = GetSubMenu(g_menu, i)) {
      CheckMenuItem(sub, kIdBsdSocket, bsd_chk);
    }
  }
  for (int cid = 1; cid <= a500::NetworkCard::kCardCount; ++cid) {
    const bool ok = a500::NetworkCard::is_compatible(cid, is_a500_series, g_cfg.a600, g_cfg.a1200, rtg_z2_box, rtg_z3_box);
    EnableMenuItem(g_menu, kIdNetCardNone + cid, MF_BYCOMMAND | (ok ? MF_ENABLED : MF_GRAYED));
    CheckMenuItem(g_menu, kIdNetCardNone + cid,
                  MF_BYCOMMAND | ((ok && g_cfg.net_card == cid) ? MF_CHECKED : MF_UNCHECKED));
  }
  const auto* net_inf = a500::NetworkCard::card_info(g_cfg.net_card);
  const bool has_net = (net_inf != nullptr);
  EnableMenuItem(g_menu, kIdNetA2065Emu, MF_BYCOMMAND | (g_cfg.net_card == 16 ? MF_ENABLED : MF_GRAYED));
  CheckMenuItem(g_menu, kIdNetA2065Emu, MF_BYCOMMAND | ((g_cfg.net_card == 16 && g_cfg.net_a2065_emu) ? MF_CHECKED : MF_UNCHECKED));
  for (int i = 0; i < 3; ++i) {
    EnableMenuItem(g_menu, kIdNetA560Ram0 + i, MF_BYCOMMAND | (g_cfg.net_card == 4 ? MF_ENABLED : MF_GRAYED));
  }
  int a560_id = (g_cfg.net_a560_ram_kb == 1024) ? kIdNetA560Ram1024 : (g_cfg.net_a560_ram_kb == 512 ? kIdNetA560Ram512 : kIdNetA560Ram0);
  CheckMenuRadioItem(g_menu, kIdNetA560Ram0, kIdNetA560Ram1024, a560_id, MF_BYCOMMAND);
  for (int i = 0; i < 4; ++i) {
    EnableMenuItem(g_menu, kIdNetQNet1200Ram0 + i, MF_BYCOMMAND | (g_cfg.net_card == 24 ? MF_ENABLED : MF_GRAYED));
  }
  int qn_id = (g_cfg.net_qnet1200_ram_mb == 8) ? kIdNetQNet1200Ram8
            : (g_cfg.net_qnet1200_ram_mb == 4) ? kIdNetQNet1200Ram4
            : (g_cfg.net_qnet1200_ram_mb == 2) ? kIdNetQNet1200Ram2 : kIdNetQNet1200Ram0;
  CheckMenuRadioItem(g_menu, kIdNetQNet1200Ram0, kIdNetQNet1200Ram8, qn_id, MF_BYCOMMAND);
  EnableMenuItem(g_menu, kIdNetQNet1200Fpu, MF_BYCOMMAND | (g_cfg.net_card == 24 ? MF_ENABLED : MF_GRAYED));
  CheckMenuItem(g_menu, kIdNetQNet1200Fpu, MF_BYCOMMAND | ((g_cfg.net_card == 24 && g_cfg.net_qnet1200_fpu) ? MF_CHECKED : MF_UNCHECKED));
  EnableMenuItem(g_menu, kIdNetInsertDrv0, MF_BYCOMMAND | (has_net ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdNetInsertDrv1,
                 MF_BYCOMMAND | ((has_net && !g_cfg.cdtv && !g_cfg.cd32) ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdNetViewManual, MF_BYCOMMAND | (has_net ? MF_ENABLED : MF_GRAYED));
  const bool has_net_pdf = has_net && net_inf->manual_pdf && net_inf->manual_pdf[0] != '\0';
  EnableMenuItem(g_menu, kIdNetViewPdf, MF_BYCOMMAND | (has_net_pdf ? MF_ENABLED : MF_GRAYED));

  // Storage (SCSI / IDE / Floppy) Expansion Cards (all 228 cards from https://amiga.resource.cx/dir/scsi):
  // dynamically enable compatible cards and grey out non-compatible cards for the current model
  if (!a500::StorageCard::is_compatible(g_cfg.scsi_card, g_cfg.a1000, is_a500_series, g_cfg.a600, g_cfg.a1200,
                                        rtg_z2_box, g_cfg.a3000 != 0, g_cfg.a4000 != 0, g_cfg.cdtv, g_cfg.cd32)) {
    g_cfg.scsi_card = 0;
  }
  EnableMenuItem(g_menu, kIdScsiCardNone, MF_BYCOMMAND | MF_ENABLED);
  CheckMenuItem(g_menu, kIdScsiCardNone, MF_BYCOMMAND | (g_cfg.scsi_card == 0 ? MF_CHECKED : MF_UNCHECKED));
  for (int cid = 1; cid <= a500::StorageCard::kCardCount; ++cid) {
    const bool ok = a500::StorageCard::is_compatible(cid, g_cfg.a1000, is_a500_series, g_cfg.a600, g_cfg.a1200,
                                                     rtg_z2_box, g_cfg.a3000 != 0, g_cfg.a4000 != 0, g_cfg.cdtv, g_cfg.cd32);
    EnableMenuItem(g_menu, kIdScsiCardNone + cid, MF_BYCOMMAND | (ok ? MF_ENABLED : MF_GRAYED));
    CheckMenuItem(g_menu, kIdScsiCardNone + cid,
                  MF_BYCOMMAND | ((ok && g_cfg.scsi_card == cid) ? MF_CHECKED : MF_UNCHECKED));
  }
  const auto* scsi_inf = a500::StorageCard::card_info(g_cfg.scsi_card);
  const bool has_scsi_card = (scsi_inf != nullptr);
  for (int i = 0; i < 4; ++i) {
    EnableMenuItem(g_menu, kIdScsiCardRam0 + i, MF_BYCOMMAND | (has_scsi_card ? MF_ENABLED : MF_GRAYED));
  }
  int sc_ram_id = (g_cfg.scsi_card_ram_mb == 8) ? kIdScsiCardRam8
                : (g_cfg.scsi_card_ram_mb == 4) ? kIdScsiCardRam4
                : (g_cfg.scsi_card_ram_mb == 2) ? kIdScsiCardRam2 : kIdScsiCardRam0;
  CheckMenuRadioItem(g_menu, kIdScsiCardRam0, kIdScsiCardRam8, sc_ram_id, MF_BYCOMMAND);
  EnableMenuItem(g_menu, kIdScsiCardInsertDrv0, MF_BYCOMMAND | (has_scsi_card ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdScsiCardInsertDrv1,
                 MF_BYCOMMAND | ((has_scsi_card && !g_cfg.cdtv && !g_cfg.cd32) ? MF_ENABLED : MF_GRAYED));
  const bool has_scsi_pkg = has_scsi_card && scsi_inf->install_pkg && scsi_inf->install_pkg[0] != '\0';
  EnableMenuItem(g_menu, kIdScsiCardMountPkg, MF_BYCOMMAND | (has_scsi_pkg ? MF_ENABLED : MF_GRAYED));
  EnableMenuItem(g_menu, kIdScsiCardViewMan, MF_BYCOMMAND | (has_scsi_card ? MF_ENABLED : MF_GRAYED));
  const bool has_scsi_pdf = has_scsi_card && scsi_inf->manual_pdf && scsi_inf->manual_pdf[0] != '\0';
  EnableMenuItem(g_menu, kIdScsiCardViewPdf, MF_BYCOMMAND | (has_scsi_pdf ? MF_ENABLED : MF_GRAYED));

  // Memory Expansion Cards (all 427 cards from https://amiga.resource.cx/dir/ram):
  // dynamically enable compatible cards and grey out non-compatible cards for the current model
  if (!a500::RamCard::is_compatible(g_cfg.ram_card, g_cfg.a1000, is_a500_series, g_cfg.a600, g_cfg.a1200,
                                    rtg_z2_box, g_cfg.a3000 != 0, g_cfg.a4000 != 0, g_cfg.cdtv)) {
    g_cfg.ram_card = 0;
  }
  EnableMenuItem(g_menu, kIdRamCardNone, MF_BYCOMMAND | MF_ENABLED);
  CheckMenuItem(g_menu, kIdRamCardNone, MF_BYCOMMAND | (g_cfg.ram_card == 0 ? MF_CHECKED : MF_UNCHECKED));
  for (int cid = 1; cid <= a500::RamCard::kCardCount; ++cid) {
    const bool ok = a500::RamCard::is_compatible(cid, g_cfg.a1000, is_a500_series, g_cfg.a600, g_cfg.a1200,
                                                 rtg_z2_box, g_cfg.a3000 != 0, g_cfg.a4000 != 0, g_cfg.cdtv);
    EnableMenuItem(g_menu, kIdRamCardNone + cid, MF_BYCOMMAND | (ok ? MF_ENABLED : MF_GRAYED));
    CheckMenuItem(g_menu, kIdRamCardNone + cid,
                  MF_BYCOMMAND | ((ok && g_cfg.ram_card == cid) ? MF_CHECKED : MF_UNCHECKED));
  }

  // Audio / Sampler / MIDI Expansion Cards (all 134 cards from https://amiga.resource.cx/dir/audio)
  if (!a500::AudioCard::is_compatible(g_cfg.audio_card, g_cfg.a1000, is_a500_series, g_cfg.a600, g_cfg.a1200,
                                      rtg_z2_box, g_cfg.a3000 != 0, g_cfg.a4000 != 0, g_cfg.cdtv, g_cfg.cd32)) {
    g_cfg.audio_card = 0;
  }
  EnableMenuItem(g_menu, kIdAudioCardNone, MF_BYCOMMAND | MF_ENABLED);
  CheckMenuItem(g_menu, kIdAudioCardNone, MF_BYCOMMAND | (g_cfg.audio_card == 0 ? MF_CHECKED : MF_UNCHECKED));
  for (int cid = 1; cid <= a500::AudioCard::kCardCount; ++cid) {
    const bool ok = a500::AudioCard::is_compatible(cid, g_cfg.a1000, is_a500_series, g_cfg.a600, g_cfg.a1200,
                                                   rtg_z2_box, g_cfg.a3000 != 0, g_cfg.a4000 != 0, g_cfg.cdtv, g_cfg.cd32);
    EnableMenuItem(g_menu, kIdAudioCardNone + cid, MF_BYCOMMAND | (ok ? MF_ENABLED : MF_GRAYED));
    CheckMenuItem(g_menu, kIdAudioCardNone + cid,
                  MF_BYCOMMAND | ((ok && g_cfg.audio_card == cid) ? MF_CHECKED : MF_UNCHECKED));
  }

  if (a500::expwin::g_exp.hwnd && IsWindow(a500::expwin::g_exp.hwnd)) {
    std::wstring wtitle = L"Expansions \u2014 " + std::wstring(machine_title(g_cfg));
    SetWindowTextW(a500::expwin::g_exp.hwnd, wtitle.c_str());
    a500::expwin::refresh_window();
  }
  CheckMenuItem(g_menu, kIdPrnOn, MF_BYCOMMAND | (g_cfg.printer ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuItem(g_menu, kIdPrnPdfDialog, MF_BYCOMMAND | (g_prn_pdf_dialog ? MF_CHECKED : MF_UNCHECKED));
  CheckMenuRadioItem(g_menu, kIdPrnModelBase, kIdPrnModelLast,
                     kIdPrnModelBase + std::clamp(g_cfg.printer_model, 0, a500::PrintSpool::kModelCount - 1),
                     MF_BYCOMMAND);
  check_video_menu();
}

// PC hardware scan code / virtual-key to Amiga raw keycode (RKRM / HRM Figure 8-10).
// Checking the PS/2 Set-1 scan code first makes UK, US, and ISO layouts map 1:1 to physical Amiga keys.
int raw_key(WPARAM vk, LPARAM lp, bool up) {
  bool ext = (lp & (1 << 24)) != 0;
  UINT sc = static_cast<UINT>((lp >> 16) & 0xFF);
  int code = -1;

  if (sc != 0 && vk != VK_LWIN && vk != VK_RWIN && vk != VK_APPS) {
    if (!ext) {
      if (sc >= 0x02 && sc <= 0x0A) code = static_cast<int>(sc - 1);       // 1..9 -> 0x01..0x09
      else if (sc == 0x0B) code = 0x0A;                                     // 0
      else if (sc == 0x0C) code = 0x0B;                                     // - _
      else if (sc == 0x0D) code = 0x0C;                                     // = +
      else if (sc == 0x0E) code = 0x41;                                     // Backspace
      else if (sc == 0x0F) code = 0x42;                                     // Tab
      else if (sc >= 0x10 && sc <= 0x1B) code = static_cast<int>(sc);       // Q..P, [, ] -> 0x10..0x1B
      else if (sc == 0x1C) code = 0x44;                                     // Return
      else if (sc == 0x1D) code = 0x63;                                     // Left Ctrl
      else if (sc >= 0x1E && sc <= 0x26) code = static_cast<int>(sc + 2);   // A..L -> 0x20..0x28
      else if (sc == 0x27) code = 0x29;                                     // ; :
      else if (sc == 0x28) code = 0x2A;                                     // ' " (US) / ' @ (UK)
      else if (sc == 0x29) code = 0x00;                                     // ` ~ (top-left)
      else if (sc == 0x2A) code = 0x60;                                     // Left Shift
      else if (sc == 0x2B) code = (vk == VK_OEM_5) ? 0x0D : 0x2B;           // ANSI \ | (0x0D) vs ISO # ~ (0x2B)
      else if (sc >= 0x2C && sc <= 0x32) code = static_cast<int>(sc + 5);   // Z..M -> 0x31..0x37
      else if (sc == 0x33) code = 0x38;                                     // , <
      else if (sc == 0x34) code = 0x39;                                     // . >
      else if (sc == 0x35) code = 0x3A;                                     // / ?
      else if (sc == 0x36) code = 0x61;                                     // Right Shift
      else if (sc == 0x37) code = 0x5D;                                     // Numpad *
      else if (sc == 0x38) code = 0x64;                                     // Left Alt
      else if (sc == 0x39) code = 0x40;                                     // Space
      else if (sc >= 0x3B && sc <= 0x44) code = 0x50 + static_cast<int>(sc - 0x3B);  // F1..F10
      else if (sc == 0x4A) code = 0x4A;                                     // Numpad -
      else if (sc == 0x4E) code = 0x5E;                                     // Numpad +
      else if (sc == 0x56) code = 0x30;                                     // ISO \ | / < > (next to LShift)
      else if (sc == 0x57) code = 0x66;                                     // F11 -> Left Amiga
      else if (sc == 0x58) code = 0x67;                                     // F12 -> Right Amiga
    } else {
      switch (sc) {
        case 0x1C: code = 0x43; break;  // Numpad Enter
        case 0x1D: code = 0x63; break;  // Right Ctrl
        case 0x35: code = 0x5C; break;  // Numpad /
        case 0x38: code = 0x65; break;  // Right Alt
        case 0x48: code = 0x4C; break;  // Up
        case 0x50: code = 0x4D; break;  // Down
        case 0x4D: code = 0x4E; break;  // Right
        case 0x4B: code = 0x4F; break;  // Left
        case 0x52: code = 0x5F; break;  // Insert -> Amiga HELP
        case 0x49: code = 0x5F; break;  // PageUp -> Amiga HELP
        case 0x53: code = 0x46; break;  // Delete
        default: break;
      }
    }
  }

  if (code < 0) {
    if (vk >= 'A' && vk <= 'Z') {
      static const int row[] = {0x20, 0x35, 0x33, 0x22, 0x12, 0x23, 0x24, 0x25, 0x17, 0x26,
                                0x27, 0x28, 0x37, 0x36, 0x18, 0x19, 0x10, 0x13, 0x21, 0x14,
                                0x16, 0x34, 0x11, 0x32, 0x15, 0x31};
      code = row[vk - 'A'];
    } else if (vk >= '0' && vk <= '9') {
      static const int num[] = {0x0A, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09};
      code = num[vk - '0'];
    } else {
      switch (vk) {
        case VK_OEM_3:      code = 0x00; break;
        case VK_OEM_MINUS:  code = 0x0B; break;
        case VK_OEM_PLUS:   code = 0x0C; break;
        case VK_OEM_5:      code = 0x0D; break;
        case VK_OEM_4:      code = 0x1A; break;
        case VK_OEM_6:      code = 0x1B; break;
        case VK_OEM_1:      code = 0x29; break;
        case VK_OEM_7:      code = 0x2A; break;
        case VK_OEM_102:    code = 0x30; break;
        case VK_OEM_COMMA:  code = 0x38; break;
        case VK_OEM_PERIOD: code = 0x39; break;
        case VK_OEM_2:      code = 0x3A; break;
        case VK_SPACE:      code = 0x40; break;
        case VK_BACK:       code = 0x41; break;
        case VK_TAB:        code = 0x42; break;
        case VK_RETURN:     code = ext ? 0x43 : 0x44; break;
        case VK_ESCAPE:     code = 0x45; break;
        case VK_DELETE:     code = 0x46; break;
        case VK_INSERT:
        case VK_PRIOR:      code = 0x5F; break;
        case VK_UP:         code = 0x4C; break;
        case VK_DOWN:       code = 0x4D; break;
        case VK_RIGHT:      code = 0x4E; break;
        case VK_LEFT:       code = 0x4F; break;
        case VK_SHIFT:
        case VK_LSHIFT:     code = 0x60; break;
        case VK_RSHIFT:     code = 0x61; break;
        case VK_CONTROL:
        case VK_LCONTROL:
        case VK_RCONTROL:   code = 0x63; break;
        case VK_MENU:       code = ext ? 0x65 : 0x64; break;
        case VK_LMENU:      code = 0x64; break;
        case VK_RMENU:      code = 0x65; break;
        case VK_LWIN:
        case VK_F11:        code = 0x66; break;
        case VK_RWIN:
        case VK_APPS:
        case VK_F12:        code = 0x67; break;
        case VK_CAPITAL:    code = 0x62; break;
        case VK_F1:         code = 0x50; break;
        case VK_F2:         code = 0x51; break;
        case VK_F3:         code = 0x52; break;
        case VK_F4:         code = 0x53; break;
        case VK_F5:         code = 0x54; break;
        case VK_F6:         code = 0x55; break;
        case VK_F7:         code = 0x56; break;
        case VK_F8:         code = 0x57; break;
        case VK_F9:         code = 0x58; break;
        case VK_F10:        code = 0x59; break;
        case VK_NUMLOCK:    code = 0x5A; break;
        case VK_SCROLL:     code = 0x5B; break;
        case VK_DIVIDE:     code = 0x5C; break;
        case VK_MULTIPLY:   code = 0x5D; break;
        case VK_SUBTRACT:   code = 0x4A; break;
        case VK_ADD:        code = 0x5E; break;
        case VK_DECIMAL:    code = 0x3C; break;
        case VK_NUMPAD0:    code = 0x0F; break;
        case VK_NUMPAD1:    code = 0x1D; break;
        case VK_NUMPAD2:    code = 0x1E; break;
        case VK_NUMPAD3:    code = 0x1F; break;
        case VK_NUMPAD4:    code = 0x2D; break;
        case VK_NUMPAD5:    code = 0x2E; break;
        case VK_NUMPAD6:    code = 0x2F; break;
        case VK_NUMPAD7:    code = 0x3D; break;
        case VK_NUMPAD8:    code = 0x3E; break;
        case VK_NUMPAD9:    code = 0x3F; break;
        default: break;
      }
    }
  }
  if (code < 0) return -1;
  return code | (up ? 0x80 : 0);
}

LRESULT CALLBACK fx_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  static HBRUSH s_bezel_br = CreateSolidBrush(RGB(198, 191, 175));
  switch (msg) {
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
      HDC hdc = reinterpret_cast<HDC>(wp);
      SetTextColor(hdc, RGB(36, 33, 29));
      SetBkColor(hdc, RGB(198, 191, 175));
      return reinterpret_cast<LRESULT>(s_bezel_br);
    }
    case WM_PAINT: {
      PAINTSTRUCT ps{};
      HDC dc = BeginPaint(hwnd, &ps);
      RECT rc{};
      GetClientRect(hwnd, &rc);
      FillRect(dc, &rc, s_bezel_br);
      // 1084 monitor cabinet 3D molded outer bevel highlight & shadow
      HPEN hi = CreatePen(PS_SOLID, 2, RGB(225, 220, 208));
      HPEN lo = CreatePen(PS_SOLID, 2, RGB(120, 113, 101));
      HGDIOBJ op = SelectObject(dc, hi);
      MoveToEx(dc, 1, rc.bottom - 2, nullptr);
      LineTo(dc, 1, 1);
      LineTo(dc, rc.right - 2, 1);
      SelectObject(dc, lo);
      MoveToEx(dc, rc.right - 2, 1, nullptr);
      LineTo(dc, rc.right - 2, rc.bottom - 2);
      LineTo(dc, 1, rc.bottom - 2);
      SelectObject(dc, op);
      DeleteObject(hi);
      DeleteObject(lo);
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_HSCROLL:
      apply_slider(hwnd, GetDlgCtrlID(reinterpret_cast<HWND>(lp)));
      return 0;
    case WM_COMMAND: {
      int id = LOWORD(wp);
      const bool keep_bezel = g_video.bezel;
      if (id == kMaskCombo && HIWORD(wp) == CBN_SELCHANGE) {
        int m = static_cast<int>(SendDlgItemMessageW(hwnd, kMaskCombo, CB_GETCURSEL, 0, 0));
        g_video.mask = m == 2 ? a500::CrtMask::Grille : m == 1 ? a500::CrtMask::Slot : a500::CrtMask::Shadow;
        save_video();
        if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
        return 0;
      } else if (id == kBezelCheck) {
        g_video.bezel = (SendDlgItemMessageW(hwnd, kBezelCheck, BM_GETCHECK, 0, 0) == BST_CHECKED);
      } else if (id == kPresetClean) {
        g_video = a500::preset_clean();
        g_video.bezel = keep_bezel;
      } else if (id == kPresetReset) {
        g_video = a500::preset_clean();
        g_video.bezel = true;
      } else if (id == kPreset1084) {
        g_video = a500::preset_1084s();
        g_video.bezel = keep_bezel;
      } else if (id == kPresetComp) {
        g_video = a500::preset_composite_tv();
        g_video.bezel = keep_bezel;
      } else if (id == kPresetRf) {
        g_video = a500::preset_bad_rf();
        g_video.bezel = keep_bezel;
      } else {
        break;
      }
      check_video_menu();
      sync_sliders(hwnd);
      save_video();
      if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
      return 0;
    }
    case WM_CLOSE:
      ShowWindow(hwnd, SW_HIDE);
      if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
      return 0;
    default:
      return DefWindowProcW(hwnd, msg, wp, lp);
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

void open_effects(HWND owner) {
  if (g_fx) {
    ShowWindow(g_fx, SW_SHOW);
    SetForegroundWindow(g_fx);
    sync_sliders(g_fx);
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
    return;
  }
  static bool registered = false;
  if (!registered) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = fx_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"A500Effects";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(198, 191, 175));
    RegisterClassW(&wc);
    registered = true;
  }
  g_fx = CreateWindowExW(WS_EX_TOOLWINDOW, L"A500Effects", L"Display Effects",
                         WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME,
                         CW_USEDEFAULT, CW_USEDEFAULT, 464, 865, owner, nullptr,
                         GetModuleHandleW(nullptr), nullptr);
  static HFONT s_fx_font = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                       DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
  auto label = [](HWND p, const wchar_t* t, int x, int y, int id) {
    HWND lbl = CreateWindowW(L"STATIC", t, WS_CHILD | WS_VISIBLE, x, y, 144, 20, p,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
    SendMessageW(lbl, WM_SETFONT, reinterpret_cast<WPARAM>(s_fx_font), TRUE);
  };
  int y = 8;
  auto add_slider = [&](int index) {
    label(g_fx, kSliderName[index], 12, y + 2, 0);
    HWND tb = CreateWindowExW(0, TRACKBAR_CLASSW, L"", WS_CHILD | WS_VISIBLE | TBS_AUTOTICKS,
                              160, y - 2, 268, 28, g_fx, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kSlider0 + index)),
                              nullptr, nullptr);
    SendMessageW(tb, TBM_SETRANGE, TRUE, MAKELONG(0, 100));
    y += 32;
  };
  // Picture knobs first: centre detent is the unchanged picture.
  add_slider(15);
  add_slider(16);
  add_slider(17);
  for (int i = 0; i < 15; ++i) add_slider(i);
  label(g_fx, L"Mask", 12, y + 4, 0);
  HWND combo = CreateWindowW(L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
                             160, y, 268, 200, g_fx, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kMaskCombo)), nullptr, nullptr);
  SendMessageW(combo, WM_SETFONT, reinterpret_cast<WPARAM>(s_fx_font), TRUE);
  SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Shadow mask"));
  SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Slot mask"));
  SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Aperture grille"));
  y += 34;
  HWND chk_bz = CreateWindowW(L"BUTTON", L"Commodore 1084 CRT monitor bezel", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                              12, y, 380, 24, g_fx, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kBezelCheck)), nullptr, nullptr);
  SendMessageW(chk_bz, WM_SETFONT, reinterpret_cast<WPARAM>(s_fx_font), TRUE);
  y += 30;
  HWND b_clean = CreateWindowW(L"BUTTON", L"Clean RGB", WS_CHILD | WS_VISIBLE, 12, y, 98, 28, g_fx,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPresetClean)), nullptr, nullptr);
  HWND b_1084 = CreateWindowW(L"BUTTON", L"1084S", WS_CHILD | WS_VISIBLE, 116, y, 76, 28, g_fx,
                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPreset1084)), nullptr, nullptr);
  HWND b_comp = CreateWindowW(L"BUTTON", L"Composite TV", WS_CHILD | WS_VISIBLE, 198, y, 120, 28, g_fx,
                              reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPresetComp)), nullptr, nullptr);
  HWND b_rf = CreateWindowW(L"BUTTON", L"Bad RF", WS_CHILD | WS_VISIBLE, 324, y, 92, 28, g_fx,
                            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPresetRf)), nullptr, nullptr);
  y += 34;
  HWND b_rst = CreateWindowW(L"BUTTON", L"Reset to defaults", WS_CHILD | WS_VISIBLE, 12, y, 176, 28, g_fx,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPresetReset)), nullptr, nullptr);
  for (HWND btn : {b_clean, b_1084, b_comp, b_rf, b_rst}) {
    SendMessageW(btn, WM_SETFONT, reinterpret_cast<WPARAM>(s_fx_font), TRUE);
  }
  sync_sliders(g_fx);
  ShowWindow(g_fx, SW_SHOW);
  if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
}

bool picture_dirty() {
  auto nz = [](float v) { return v > 0.004f; };
  auto off = [](float v) { return std::fabs(v - 0.5f) > 0.004f; };
  if (g_video.path != a500::VideoPath::Rgb) return true;
  if (off(g_video.brightness) || off(g_video.contrast) || off(g_video.colour)) return true;
  return nz(g_video.noise) || nz(g_video.ghost) || nz(g_video.tuning) || nz(g_video.bleed) ||
         g_video.sharpness < 0.996f || nz(g_video.scanline) || nz(g_video.bloom) || nz(g_video.persistence) ||
         nz(g_video.curvature) || nz(g_video.mask_strength) || nz(g_video.convergence) || nz(g_video.reflection) ||
         nz(g_video.glare);
}

void draw_lamp(HDC dc, int x, int y, int d, COLORREF core, COLORREF hot) {
  HBRUSH bezel = CreateSolidBrush(RGB(24, 24, 28));
  RECT outer{x, y, x + d, y + d};
  HBRUSH old = static_cast<HBRUSH>(SelectObject(dc, bezel));
  Ellipse(dc, outer.left, outer.top, outer.right, outer.bottom);
  SelectObject(dc, old);
  DeleteObject(bezel);
  HBRUSH body = CreateSolidBrush(core);
  old = static_cast<HBRUSH>(SelectObject(dc, body));
  Ellipse(dc, x + 2, y + 2, x + d - 2, y + d - 2);
  SelectObject(dc, old);
  DeleteObject(body);
  HBRUSH spot = CreateSolidBrush(hot);
  old = static_cast<HBRUSH>(SelectObject(dc, spot));
  Ellipse(dc, x + d / 3, y + d / 5, x + d / 3 + d / 4, y + d / 5 + d / 4);
  SelectObject(dc, old);
  DeleteObject(spot);
}

void sync_view_res_menu(HWND hwnd) {
  if (!g_menu || !hwnd) return;
  RECT cr{};
  GetClientRect(hwnd, &cr);
  const int bar = g_status_bar ? 34 : 0;
  const int vw = cr.right;
  const int vh = cr.bottom - bar;
  int match = -1;
  for (int i = 0; i < kViewResCount; ++i) {
    if (vw == kViewRes[i].w && vh == kViewRes[i].h) {
      match = i;
      break;
    }
  }
  for (int i = 0; i < kViewResCount; ++i) {
    CheckMenuItem(g_menu, kIdViewResBase + i,
                  MF_BYCOMMAND | (i == match ? MF_CHECKED : MF_UNCHECKED));
  }
}

void apply_view_resolution(HWND hwnd, int target_vw, int target_vh) {
  if (!hwnd) return;
  if (IsZoomed(hwnd)) ShowWindow(hwnd, SW_RESTORE);
  RECT work{};
  HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi{sizeof(mi)};
  if (mon && GetMonitorInfoW(mon, &mi)) {
    work = mi.rcWork;
  } else {
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
  }
  RECT wr{}, cr{};
  GetWindowRect(hwnd, &wr);
  GetClientRect(hwnd, &cr);
  const int bar = g_status_bar ? 34 : 0;
  const int nc_w = (wr.right - wr.left) - cr.right;
  const int nc_h = (wr.bottom - wr.top) - cr.bottom;
  const int max_vw = std::max(400, static_cast<int>(work.right - work.left) - nc_w);
  const int max_vh = std::max(300, static_cast<int>(work.bottom - work.top) - nc_h - bar);
  int k = std::max(100, std::min(target_vw / 4, target_vh / 3));
  const int max_k = std::max(100, std::min(max_vw / 4, max_vh / 3));
  k = std::min(k, max_k);
  int vw = k * 4;
  int vh = k * 3;
  SetWindowPos(hwnd, nullptr, 0, 0, vw + nc_w, vh + bar + nc_h,
               SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
  // Second pass compensates for menu-bar line wrapping (1 <-> 2 rows at narrow widths).
  GetClientRect(hwnd, &cr);
  GetWindowRect(hwnd, &wr);
  const int new_nc_w = (wr.right - wr.left) - cr.right;
  const int new_nc_h = (wr.bottom - wr.top) - cr.bottom;
  const int want_ch = vh + bar;
  if (cr.right != vw || cr.bottom != want_ch) {
    int win_w = vw + new_nc_w;
    int win_h = want_ch + new_nc_h;
    if (win_h > (work.bottom - work.top)) {
      const int avail_vh = std::max(300, static_cast<int>(work.bottom - work.top) - new_nc_h - bar);
      const int fit_k = std::max(100, std::min(vw / 4, avail_vh / 3));
      vw = fit_k * 4;
      vh = fit_k * 3;
      win_w = vw + new_nc_w;
      win_h = vh + bar + new_nc_h;
    }
    SetWindowPos(hwnd, nullptr, 0, 0, win_w, win_h,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
  }
  sync_view_res_menu(hwnd);
  InvalidateRect(hwnd, nullptr, FALSE);
}

struct DisksUiRects {
  RECT enable_rc[2]{};
  RECT wp_rc[2]{};
  RECT insert_rc[2]{};
  RECT eject_rc[2]{};
  RECT bay_rc[2]{};
  RECT turbo_rc{};
  RECT mkadf_rc{};
  RECT swsearch_rc{};
};

DisksUiRects g_disks_ui{};
uint64_t g_disks_last_sig = 0;

std::wstring file_basename(const std::string& path) {
  if (path.empty()) return L"";
  std::error_code ec;
  auto p = std::filesystem::path(widen(path)).filename();
  return p.wstring();
}

void do_insert_adf(int unit, const std::string& raw_path, bool from_drop) {
  if (unit < 0 || unit > 1 || raw_path.empty()) return;
  if ((g_cfg.cdtv || g_cfg.cd32) && unit != 0) {
    MessageBoxW(g_hwnd,
                L"Amiga CDTV and CD32 support 1 optional external floppy drive (DF0:).",
                L"Floppy Drives", MB_OK | MB_ICONINFORMATION);
    return;
  }
  std::string path = raw_path;
  std::string ext = std::filesystem::path(widen(raw_path)).extension().string();
  for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  bool is_lha_mount = (ext == ".lha" || ext == ".lzh" || ext == ".lhz" ||
                       ext == ".img" || ext == ".ima" || ext == ".vfd" || ext == ".flp" ||
                       ext == ".st" || ext == ".msa" || ext == ".d64" || ext == ".d71" ||
                       ext == ".d81" || ext == ".dsk" || ext == ".do" || ext == ".po" ||
                       ext == ".nib" || ext == ".mac" || ext == ".dc42" || ext == ".ssd" ||
                       ext == ".dsd" || ext == ".cw" ||
                       raw_path.find("_lha_drive.adf") != std::string::npos);
  if (ext == ".lha" || ext == ".lzh" || ext == ".lhz") {
    std::error_code ec;
    auto disks_dir = exe_dir() / "disks";
    std::filesystem::create_directories(disks_dir, ec);
    auto stem = std::filesystem::path(widen(raw_path)).stem().wstring();
    std::string out_adf = narrow((disks_dir / (stem + L"_lha_drive.adf")).wstring());
    if (!a500::create_adf_from_lha(raw_path, out_adf)) {
      MessageBoxW(g_hwnd, L"Could not mount .LHA / .LHZ / .LZH archive as a virtual Amiga drive.",
                  L"Mount LHA Drive", MB_OK | MB_ICONWARNING);
      return;
    }
    path = out_adf;
  } else if (ext == ".dms") {
    std::error_code ec;
    auto disks_dir = exe_dir() / "disks";
    std::filesystem::create_directories(disks_dir, ec);
    auto stem = std::filesystem::path(widen(raw_path)).stem().wstring();
    std::string out_adf = narrow((disks_dir / (stem + L"_dms.adf")).wstring());
    if (a500::convert_dms_to_adf(raw_path, out_adf)) {
      path = out_adf;
    }
  } else if (ext == ".zip") {
    std::error_code ec;
    auto disks_dir = exe_dir() / "disks";
    std::filesystem::create_directories(disks_dir, ec);
    auto extracted = a500::swsearch::extract_zip_to_disks(std::filesystem::path(widen(raw_path)), disks_dir);
    if (extracted.empty()) {
      MessageBoxW(g_hwnd, L"No .ADF, .DMS, or .LHA/.LHZ disk images were found inside the .ZIP archive.",
                  L"Unzip & Mount Disk", MB_OK | MB_ICONWARNING);
      return;
    }
    path = narrow(extracted[0].wstring());
    is_lha_mount = (path.find("_lha_drive.adf") != std::string::npos);
    if (extracted.size() > 1 && unit == 0 && !g_cfg.cdtv && !g_cfg.cd32) {
      do_insert_adf(1, narrow(extracted[1].wstring()), true);
    }
  }
  // When mounting an .LHA / .LHZ / .LZH virtual folder/disk via automatic slot selection (from_drop),
  // prefer DF1: if DF0: is occupied or if the system has no hard drive (so DF0: stays free for boot disks).
  if (is_lha_mount && from_drop && unit == 0 && !g_cfg.cdtv && !g_cfg.cd32 &&
      (!g_cfg.df0.empty() || g_cfg.hdf.empty())) {
    unit = 1;
  }
  if (unit == 0) {
    g_cfg.df0 = path;
    if (from_drop || !g_cfg.df0_enabled) g_cfg.df0_enabled = true;
    if (g_cfg.cd32) g_cfg.cd32_ext_floppy = true;
  } else {
    g_cfg.df1 = path;
    if (from_drop || !g_cfg.df1_enabled) g_cfg.df1_enabled = true;
  }
  if (!g_cfg.cdtv && !g_cfg.cd32 && g_cfg.drives < 2) g_cfg.drives = 2;
  const bool wp = (unit == 0) ? g_cfg.df0_protect : g_cfg.df1_protect;
  const bool en = (unit == 0) ? g_cfg.df0_enabled : g_cfg.df1_enabled;
  if (g_mac) {
    g_mac->set_floppy_enabled(unit, en);
    g_mac->insert_floppy(unit, path, wp);
  }
  save_roms();
  check_ram_menu();
  sync_disks_window();
  if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);

  // When manually inserting an .ADF, .DMS, or .ZIP disk (from_drop == false and not an LHA virtual folder),
  // offer Mount & Reboot vs Mount Only.
  if (!from_drop && !is_lha_mount && unit == 0 && g_mac) {
    std::wstring prompt = L"Disk mounted in DF0:: " + file_basename(path) +
                          L"\n\nClick [Yes] to Reboot Amiga and boot from this disk now\n"
                          L"Click [No] to Mount Disk Only on current system (no reboot)";
    if (MessageBoxW(g_hwnd, prompt.c_str(), L"Mount Disk (.ADF / .DMS / .ZIP)",
                    MB_YESNO | MB_ICONQUESTION) == IDYES) {
      g_mac->reset();
      if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
    }
  }
}

void do_browse_mount_lha(HWND owner, int unit) {
  auto p = open_file(owner, L"Amiga LHA / LHZ / LZH Archive (*.lha;*.lhz;*.lzh)\0*.lha;*.lhz;*.lzh\0All files\0*.*\0");
  if (!p.empty()) {
    do_insert_adf(unit, p, true);
  }
}

void do_eject_adf(int unit) {
  if (unit < 0 || unit > 1) return;
  if (unit == 0) g_cfg.df0.clear();
  else g_cfg.df1.clear();
  if (g_mac) g_mac->eject_floppy(unit);
  save_roms();
  sync_disks_window();
  if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
}

void do_toggle_floppy_enable(int unit) {
  if (unit < 0 || unit > 1) return;
  if ((g_cfg.cdtv || g_cfg.cd32) && unit != 0) {
    MessageBoxW(g_hwnd,
                L"Amiga CDTV and CD32 support 1 optional external floppy drive (DF0:).",
                L"Floppy Drives", MB_OK | MB_ICONINFORMATION);
    return;
  }
  bool& flag = (unit == 0) ? g_cfg.df0_enabled : g_cfg.df1_enabled;
  flag = !flag;
  if (unit == 0 && g_cfg.cd32) g_cfg.cd32_ext_floppy = flag;
  if (g_mac) g_mac->set_floppy_enabled(unit, flag);
  save_roms();
  check_ram_menu();
  sync_disks_window();
  if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
}

void do_toggle_floppy_wp(int unit) {
  if (unit < 0 || unit > 1) return;
  bool& flag = (unit == 0) ? g_cfg.df0_protect : g_cfg.df1_protect;
  flag = !flag;
  if (g_mac) g_mac->set_floppy_write_protected(unit, flag);
  save_roms();
  sync_disks_window();
  if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
}

void do_create_blank_adf(HWND owner, a500::AdfKind kind = a500::AdfKind::Ofs, bool hd = false) {
  wchar_t buf[MAX_PATH] = {};
  if (hd) {
    wcsncpy_s(buf, L"Blank_HD_144_FFS.adf", _TRUNCATE);
  } else if (kind == a500::AdfKind::Ffs) {
    wcsncpy_s(buf, L"Blank_35_FFS.adf", _TRUNCATE);
  } else {
    wcsncpy_s(buf, L"Blank_35_OFS.adf", _TRUNCATE);
  }
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner = owner;
  ofn.lpstrFile = buf;
  ofn.nMaxFile = MAX_PATH;
  ofn.lpstrFilter = L"Amiga Floppy Image (*.adf)\0*.adf\0";
  ofn.lpstrTitle = hd ? L"Create HD 1.4 / 1.76 MB FFS 3.5\" Floppy Blank (.adf)"
                      : (kind == a500::AdfKind::Ffs ? L"Create FFS 3.5\" Disc Blank (880 KB .adf)"
                                                    : L"Create OFS 3.5\" Disc Blank (880 KB .adf)");
  ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  if (!GetSaveFileNameW(&ofn)) return;
  std::string path = narrow(buf);
  if (path.size() < 4 || _stricmp(path.c_str() + path.size() - 4, ".adf") != 0) path += ".adf";
  const char* vol_label = hd ? "Empty_HD_FFS" : (kind == a500::AdfKind::Ffs ? "Empty_FFS" : "Empty");
  if (!a500::create_adf(path, kind, vol_label, hd)) {
    MessageBoxW(owner, L"Could not write the ADF image.", L"Create Blank Floppy", MB_OK);
    return;
  }
  if (hd) {
    g_cfg.hd_floppy = true;
    save_roms();
    check_ram_menu();
  }
  int target = g_cfg.df0.empty() ? 0 : (g_cfg.df1.empty() ? 1 : 0);
  do_insert_adf(target, path, true);
}

std::string ensure_pfs3_install_disk() {
  std::string existing = resolve_asset("disks/PFS3_Install.adf", "drivers/pfs3_filesystem_install.adf");
  std::error_code ec;
  if (!existing.empty() && std::filesystem::exists(widen(existing), ec) &&
      std::filesystem::file_size(widen(existing), ec) >= 901120u) {
    return existing;
  }
  std::string lha_src = resolve_asset("disks/pfs3aio.lha", "drivers/pfs3aio.lha");
  if (lha_src.empty()) return "";
  auto out_p1 = exe_dir() / "disks" / "PFS3_Install.adf";
  auto out_p2 = exe_dir() / "drivers" / "pfs3_filesystem_install.adf";
  std::filesystem::create_directories(out_p1.parent_path(), ec);
  std::filesystem::create_directories(out_p2.parent_path(), ec);
  std::string s1 = narrow(out_p1.wstring());
  std::string s2 = narrow(out_p2.wstring());
  if (a500::create_adf_from_lha(lha_src, s1)) {
    std::filesystem::copy_file(out_p1, out_p2, std::filesystem::copy_options::overwrite_existing, ec);
    return s1;
  }
  return "";
}

void do_insert_cdrom_path(HWND owner, const std::string& path) {
  if (path.empty()) return;
  if (!cdrom_model_ok()) {
    MessageBoxW(owner,
                L"CD-ROM is supported on Amiga CDTV, A500 + A570, Amiga 600HD, Amiga 2500, Amiga 3000, and Amiga 4000.\n\nSelect one of those models (or attach a side A570 / A600 hard drive) first.",
                L"CD-ROM", MB_OK | MB_ICONINFORMATION);
    return;
  }
  a500::CdRomImage probe;
  if (!a500::load_cdrom_image(path, probe)) {
    MessageBoxW(owner, L"Could not load CD-ROM image (.iso, .cue/.bin, or .img).", L"CD-ROM", MB_OK);
    return;
  }
  g_cfg.cdrom = path;
  g_cfg.cdrom_enabled = true;
  if (!g_mac || !g_mac->gvp_cdrom_ready()) {
    save_roms();
    check_ram_menu();
    rebuild();
  } else {
  g_mac->insert_cdrom(path);
    save_roms();
    sync_storage_menus();
  }
  if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
}

void open_manual_in_host_viewer(HWND hwnd, const char* rel_path, const char* alt_rel_path = nullptr) {
  std::string mpath = resolve_asset(rel_path, alt_rel_path);
  if (mpath.empty() && rel_path && rel_path[0] != '\0') {
    mpath = (exe_dir() / rel_path).string();
  }
  if (!mpath.empty()) {
    ShellExecuteW(hwnd, L"open", widen(mpath).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  }
}

void open_software_search(HWND owner, int initial_source_idx = -1, int initial_cat_idx = -1) {
  a500::swsearch::HostCallbacks cb;
  cb.get_disks_dir = []() -> std::filesystem::path {
    std::error_code ec;
    auto p1 = exe_dir() / "disks";
    if (std::filesystem::exists(p1, ec)) return p1;
    auto p2 = std::filesystem::current_path(ec) / "disks";
    if (std::filesystem::exists(p2, ec)) return p2;
    return p1;
  };
  cb.get_docs_dir = []() -> std::filesystem::path {
    std::error_code ec;
    auto p1 = exe_dir() / "Docs";
    if (std::filesystem::exists(p1, ec)) return p1;
    auto p2 = std::filesystem::current_path(ec) / "Docs";
    if (std::filesystem::exists(p2, ec)) return p2;
    std::filesystem::create_directories(p1, ec);
    return p1;
  };
  cb.insert_adf = [](int unit, const std::string& p) { do_insert_adf(unit, p, true); };
  cb.insert_cdrom = [](HWND w, const std::string& p) { do_insert_cdrom_path(w, p); };
  cb.browse_mount_lha = [](HWND w, int unit) { do_browse_mount_lha(w, unit); };
  cb.reboot_amiga = []() {
    if (g_mac) g_mac->reset();
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
  };
  cb.on_doc_downloaded = []() {
    a500::bookshelf::refresh_if_open();
  };
  a500::swsearch::open_window(owner, cb, initial_source_idx, initial_cat_idx);
}

void open_bookshelf_window(HWND owner) {
  if (g_mouse_captured) release_mouse();
  a500::bookshelf::BookshelfCallbacks cb;
  cb.get_docs_dir = []() -> std::filesystem::path {
    std::error_code ec;
    auto p1 = exe_dir() / "Docs";
    if (std::filesystem::exists(p1, ec)) return p1;
    auto p2 = std::filesystem::current_path(ec) / "Docs";
    if (std::filesystem::exists(p2, ec)) return p2;
    std::filesystem::create_directories(p1, ec);
    return p1;
  };
  cb.get_manuals_dir = []() -> std::filesystem::path {
    std::error_code ec;
    auto p1 = exe_dir() / "manuals";
    if (std::filesystem::exists(p1, ec)) return p1;
    auto p2 = std::filesystem::current_path(ec) / "manuals";
    if (std::filesystem::exists(p2, ec)) return p2;
    return p1;
  };
  cb.open_online_book_search = [owner]() {
    // Open Software & Documentation Search pre-filtered to Category 5 ("Books / Manuals / Docs")
    open_software_search(owner, 0, 5);
  };
  a500::bookshelf::open_window(owner, cb);
}

void rpi_attach_sd_dialog(HWND owner) {
  if (!g_mac || !g_mac->pistorm_active()) return;
  wchar_t file[MAX_PATH] = {};
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner = owner;
  ofn.lpstrFilter = L"microSD Card Images (*.img;*.vhd;*.raw;*.bin)\0*.img;*.vhd;*.raw;*.bin\0All Files\0*.*\0";
  ofn.lpstrFile = file;
  ofn.nMaxFile = MAX_PATH;
  ofn.lpstrTitle = L"Attach Raspberry Pi 3A+ microSD Card Image (PiStorm)";
  ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
  std::wstring init_dir = (exe_dir() / "disks").wstring();
  ofn.lpstrInitialDir = init_dir.c_str();
  if (GetOpenFileNameW(&ofn)) {
    std::string p = narrow(file);
    g_cfg.pistorm_sd_path = p;
    g_mac->rpi_direct().attach_sd(p);
    save_roms();
    InvalidateRect(owner, nullptr, FALSE);
  }
}

void handle_rpi_host_action(HWND hwnd, a500::RpiDirectConsole::HostAction act) {
  if (act == a500::RpiDirectConsole::HostAction::RequestAttachSd) {
    rpi_attach_sd_dialog(hwnd);
  } else if (act == a500::RpiDirectConsole::HostAction::SwitchToRtg) {
    g_cfg.display_input_mode = 2;
    if (g_mac) g_mac->set_display_input_mode(2);
    check_video_menu();
    save_roms();
    update_window_title();
    trigger_video_input_osd();
    InvalidateRect(hwnd, nullptr, FALSE);
  }
}

void handle_dropped_files(HWND owner, HDROP hdrop, int preferred_floppy_unit) {
  if (g_mouse_captured) release_mouse();
  UINT count = DragQueryFileW(hdrop, 0xFFFFFFFFu, nullptr, 0);
  int next_adf_unit = (preferred_floppy_unit == 0 || preferred_floppy_unit == 1)
                          ? preferred_floppy_unit
                          : (g_cfg.df0.empty() ? 0 : (g_cfg.df1.empty() ? 1 : 0));
  int mounted_adfs = 0;
  for (UINT i = 0; i < count; ++i) {
    wchar_t wpath[MAX_PATH] = {};
    if (!DragQueryFileW(hdrop, i, wpath, MAX_PATH)) continue;
    std::string path = narrow(wpath);
    std::string ext = std::filesystem::path(wpath).extension().string();
    for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (ext == ".lha" || ext == ".lzh" || ext == ".lhz") {
      // Dropped .LHA / .LZH / .LHZ: copy the file directly to WORK: (disks/work.hdf) without resetting.
      std::string work_path = a500::ensure_work_hdf((exe_dir() / "disks" / "work.hdf").string());
      std::string base_name = std::filesystem::path(wpath).filename().string();
      if (a500::copy_file_to_ffs_hdf(work_path, path, base_name)) {
        if (g_mac) {
          g_mac->reload_hd_slot_live(1);
        }
        sync_disks_window();
        MessageBoxW(owner,
                    (L"Copied '" + widen(base_name) + L"' to WORK: (" + widen(work_path) +
                     L").\n\nNo reset performed — the file is ready in WORK:.").c_str(),
                    L"Copied Archive to WORK:", MB_OK | MB_ICONINFORMATION);
      } else {
        MessageBoxW(owner,
                    (L"Could not copy '" + widen(base_name) + L"' to WORK: (" + widen(work_path) + L").").c_str(),
                    L"Copy to WORK:", MB_OK | MB_ICONWARNING);
      }
    } else if (ext == ".adf" || ext == ".dms" || ext == ".zip") {
      int unit = (mounted_adfs == 0) ? next_adf_unit : (1 - next_adf_unit);
      do_insert_adf(unit, path, true);
      ++mounted_adfs;
    } else if (g_mac && g_mac->showing_rpi_direct() &&
               (ext == ".img" || ext == ".vhd" || ext == ".raw" || ext == ".bin")) {
      // Dropped disk/SD image while viewing RPi 3 Direct HDMI: attach directly as PiStorm microSD card.
      g_cfg.pistorm_sd_path = path;
      g_mac->rpi_direct().attach_sd(path);
      save_roms();
      InvalidateRect(owner, nullptr, FALSE);
    } else if (ext == ".iso" || ext == ".cue" || ext == ".bin") {
      do_insert_cdrom_path(owner, path);
    } else if (ext == ".img") {
      a500::CdRomImage cd;
      if (a500::load_cdrom_image(path, cd) && !cd.volume_id.empty()) {
        do_insert_cdrom_path(owner, path);
      } else if (g_cfg.cdtv || g_cfg.cd32) {
        MessageBoxW(owner,
                    g_cfg.cd32 ? L"Amiga CD32 does not have a hard drive option."
                               : L"Amiga CDTV does not have a hard drive option.",
                    L"Hard Drives", MB_OK | MB_ICONINFORMATION);
      } else if (!disk_in_use(path)) {
        int slot = (!g_cfg.hdf.empty() && g_cfg.hd1.empty()) ? 1 : 0;
        if (slot == 1) g_cfg.hd1 = path;
        else g_cfg.hdf = path;
        if (g_mac) g_mac->attach_hd_live(slot, path, slot == 0 ? g_cfg.hd0_ro : g_cfg.hd1_ro);
        a500::settle_hard_disks(g_cfg);
        save_roms();
        check_ram_menu();
        sync_storage_menus();
        sync_disks_window();
      }
    } else if (ext == ".hdf" || ext == ".hdz") {
      if (g_cfg.cdtv || g_cfg.cd32) {
        MessageBoxW(owner,
                    g_cfg.cd32 ? L"Amiga CD32 does not have a hard drive option."
                               : L"Amiga CDTV does not have a hard drive option.",
                    L"Hard Drives", MB_OK | MB_ICONINFORMATION);
      } else if (!disk_in_use(path)) {
        // Attach dropped .HDF / .HDZ live without resetting the machine.
        int slot = 0;
        if (!g_cfg.hdf.empty() &&
            (g_cfg.a600 || g_cfg.a1200 || g_cfg.walker || g_cfg.a4000 != 0 || g_cfg.a3000 != 0 || g_cfg.a2500 != 0)) {
          slot = 1;
          g_cfg.hd1 = path;
        } else {
          if (!g_cfg.a600 && !g_cfg.a1200 && !g_cfg.walker && g_cfg.a4000 == 0 && g_cfg.a3000 == 0 && g_cfg.a2500 == 0 &&
              g_cfg.side == 2) {
            g_cfg.side = 0;
            if (g_cfg.boot_rom.empty()) g_cfg.boot_rom = resolve_asset("roms/guru/gururomgvp.bin");
          }
          g_cfg.hdf = path;
        }
        if (g_mac) {
          g_mac->attach_hd_live(slot, path, slot == 0 ? g_cfg.hd0_ro : g_cfg.hd1_ro);
          report_hd_image_error(owner);
        }
        a500::settle_hard_disks(g_cfg);
        save_roms();
        check_ram_menu();
        sync_storage_menus();
        sync_disks_window();
      }
    } else if (ext == ".rom") {
      if (a500::check_rom_file(path, a500::RomKind::Kickstart) == a500::RomCheck::Ok) {
        g_cfg.kickstart = path;
        save_roms();
        check_ram_menu();
        rebuild();
      }
    }
  }
  DragFinish(hdrop);
  if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
}

uint64_t compute_disks_sig() {
  uint64_t h = 14695981039346656037ull;
  auto mix = [&](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
  mix(g_cfg.turbo_floppy ? 1 : 0);
  for (int u = 0; u < 2; ++u) {
    mix(g_mac ? (g_mac->floppy_enabled(u) ? 1 : 0) : 0);
    mix(g_mac ? (g_mac->floppy_led(u) ? 2 : 0) : 0);
    mix(g_mac ? (g_mac->floppy_inserted(u) ? 4 : 0) : 0);
    mix(g_mac ? (g_mac->floppy_write_protected(u) ? 8 : 0) : 0);
    mix(g_mac ? static_cast<uint64_t>(g_mac->floppy_cylinder(u) * 2 + g_mac->floppy_side(u)) : 0);
    const std::string& p = (u == 0) ? g_cfg.df0 : g_cfg.df1;
    mix(p.size());
    for (unsigned char c : p) mix(c);
  }
  return h;
}

void sync_disks_window() {
  if (!g_disks_wnd || !IsWindowVisible(g_disks_wnd)) return;
  const uint64_t sig = compute_disks_sig();
  if (sig != g_disks_last_sig) {
    g_disks_last_sig = sig;
    InvalidateRect(g_disks_wnd, nullptr, FALSE);
  }
}

void draw_round_box(HDC dc, const RECT& r, int rx, COLORREF fill, COLORREF border) {
  HBRUSH br = CreateSolidBrush(fill);
  HPEN pen = CreatePen(PS_SOLID, 1, border);
  HGDIOBJ obr = SelectObject(dc, br);
  HGDIOBJ open = SelectObject(dc, pen);
  RoundRect(dc, r.left, r.top, r.right, r.bottom, rx, rx);
  SelectObject(dc, obr);
  SelectObject(dc, open);
  DeleteObject(br);
  DeleteObject(pen);
}

void draw_floppy_bay(HDC dc, int unit, const RECT& bay, HFONT font_bold, HFONT font_sm, HFONT font_mono) {
  const bool en = g_mac ? g_mac->floppy_enabled(unit) : (unit == 0 ? g_cfg.df0_enabled : g_cfg.df1_enabled);
  const bool ins = g_mac && g_mac->floppy_inserted(unit);
  const bool wp = g_mac ? g_mac->floppy_write_protected(unit) : (unit == 0 ? g_cfg.df0_protect : g_cfg.df1_protect);
  const bool led = en && g_mac && g_mac->floppy_led(unit);
  const int cyl = g_mac ? g_mac->floppy_cylinder(unit) : 0;
  const int side = g_mac ? g_mac->floppy_side(unit) : 0;
  const std::string& path = (unit == 0) ? g_cfg.df0 : g_cfg.df1;

  g_disks_ui.bay_rc[unit] = bay;
  // Authentic Amiga putty-beige 3.5" drive faceplate (dimmed when disabled).
  COLORREF shell_bg = en ? RGB(208, 200, 182) : RGB(148, 146, 142);
  COLORREF shell_edge = en ? RGB(130, 122, 108) : RGB(100, 98, 96);
  draw_round_box(dc, bay, 12, shell_bg, shell_edge);

  HPEN hi_pen = CreatePen(PS_SOLID, 1, en ? RGB(236, 230, 216) : RGB(168, 166, 162));
  HGDIOBJ op = SelectObject(dc, hi_pen);
  MoveToEx(dc, bay.left + 8, bay.top + 2, nullptr);
  LineTo(dc, bay.right - 8, bay.top + 2);
  SelectObject(dc, op);
  DeleteObject(hi_pen);

  // Header row: drive name + track readout + rectangular Amiga LED.
  SetBkMode(dc, TRANSPARENT);
  SelectObject(dc, font_bold);
  SetTextColor(dc, en ? RGB(34, 32, 30) : RGB(80, 78, 76));
  wchar_t title[64];
  wsprintfW(title, L"DF%d:  %s", unit, unit == 0 ? L"Internal 3.5\" DD Drive" : L"External 3.5\" DD Drive");
  TextOutW(dc, bay.left + 16, bay.top + 12, title, lstrlenW(title));

  SelectObject(dc, font_mono);
  SetTextColor(dc, en ? RGB(58, 56, 52) : RGB(96, 94, 90));
  wchar_t trk[32];
  wsprintfW(trk, L"TRK %02d  HEAD %d", cyl, side);
  TextOutW(dc, bay.right - 224, bay.top + 14, trk, lstrlenW(trk));

  // Rectangular Amiga floppy in-use LED + bezel.
  RECT led_frame{bay.right - 98, bay.top + 14, bay.right - 56, bay.top + 28};
  draw_round_box(dc, led_frame, 3, RGB(44, 42, 38), RGB(26, 24, 22));
  RECT led_core{led_frame.left + 3, led_frame.top + 3, led_frame.right - 3, led_frame.bottom - 3};
  COLORREF led_col = !en ? RGB(52, 46, 44) : led ? RGB(255, 118, 28) : RGB(78, 32, 18);
  HBRUSH lbr = CreateSolidBrush(led_col);
  FillRect(dc, &led_core, lbr);
  DeleteObject(lbr);
  if (led) {
    RECT glow{led_core.left + 4, led_core.top + 2, led_core.right - 4, led_core.top + 4};
    HBRUSH gbr = CreateSolidBrush(RGB(255, 225, 130));
    FillRect(dc, &glow, gbr);
    DeleteObject(gbr);
  }
  SelectObject(dc, font_sm);
  SetTextColor(dc, en ? RGB(64, 58, 50) : RGB(96, 94, 90));
  TextOutW(dc, bay.right - 50, bay.top + 14, L"BUSY", 4);

  // Recessed 3.5" diskette slot bay.
  RECT bezel_in{bay.left + 16, bay.top + 42, bay.right - 16, bay.top + 114};
  draw_round_box(dc, bezel_in, 8, RGB(180, 172, 155), RGB(114, 108, 96));

  RECT slot{bezel_in.left + 18, bezel_in.top + 28, bezel_in.right - 56, bezel_in.top + 42};
  draw_round_box(dc, slot, 4, RGB(28, 28, 30), RGB(14, 14, 16));
  // Eject notch + Amiga 3.5" rectangular manual eject button on right.
  RECT cut{slot.left + (slot.right - slot.left) / 2 - 42, slot.top - 5, slot.left + (slot.right - slot.left) / 2 + 42,
           slot.bottom + 5};
  draw_round_box(dc, cut, 4, RGB(34, 34, 36), RGB(18, 18, 20));

  RECT ej_phys{bezel_in.right - 44, bezel_in.top + 25, bezel_in.right - 12, bezel_in.top + 45};
  draw_round_box(dc, ej_phys, 4, RGB(154, 148, 134), RGB(98, 92, 82));

  if (ins) {
    // Draw inserted 3.5" floppy diskette edge protruding slightly with label & WP tab.
    RECT disk{slot.left + 14, bezel_in.top + 14, slot.right - 14, bezel_in.top + 56};
    draw_round_box(dc, disk, 5, RGB(44, 86, 150), RGB(22, 46, 86));
    // Sliding metal shutter detail.
    RECT shutter{disk.left + 18, disk.top + 2, disk.left + 118, disk.top + 14};
    draw_round_box(dc, shutter, 3, RGB(196, 202, 210), RGB(120, 128, 138));
    // Write-protect corner indicator.
    RECT wp_win{disk.right - 22, disk.top + 8, disk.right - 10, disk.top + 20};
    draw_round_box(dc, wp_win, 2, wp ? RGB(30, 32, 36) : RGB(214, 72, 54), RGB(20, 26, 40));
    // Printed disk label strip.
    RECT lbl{shutter.right + 12, disk.top + 8, disk.right - 32, disk.bottom - 6};
    draw_round_box(dc, lbl, 3, RGB(244, 240, 224), RGB(190, 186, 170));
    SelectObject(dc, font_bold);
    SetTextColor(dc, RGB(24, 32, 56));
    std::wstring fname = file_basename(path);
    if (fname.empty()) fname = L"Mounted ADF";
    wchar_t line[128];
    wsprintfW(line, L"%s  [%s]", fname.c_str(), wp ? L"Read-Only" : L"Writable");
    RECT txt_rc{lbl.left + 8, lbl.top + 4, lbl.right - 6, lbl.bottom - 2};
    DrawTextW(dc, line, -1, &txt_rc, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
  } else {
    SelectObject(dc, font_sm);
    SetTextColor(dc, en ? RGB(86, 82, 74) : RGB(104, 102, 98));
    RECT msg_rc{bezel_in.left + 16, bezel_in.top + 46, bezel_in.right - 56, bezel_in.bottom - 4};
    DrawTextW(dc, en ? L"Empty — Drop an .ADF file here or click Insert..." : L"Drive disabled — Toggle Enable to connect",
              -1, &msg_rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER);
  }

  // Bottom control bar with 4 toggle/action buttons.
  const int by = bay.top + 124;
  const int bh = 32;
  g_disks_ui.enable_rc[unit] = {bay.left + 16, by, bay.left + 136, by + bh};
  g_disks_ui.wp_rc[unit] = {bay.left + 146, by, bay.left + 300, by + bh};
  g_disks_ui.insert_rc[unit] = {bay.left + 310, by, bay.left + 426, by + bh};
  g_disks_ui.eject_rc[unit] = {bay.left + 436, by, bay.right - 16, by + bh};

  draw_round_box(dc, g_disks_ui.enable_rc[unit], 6, en ? RGB(54, 134, 72) : RGB(114, 114, 118),
                 en ? RGB(32, 88, 44) : RGB(78, 78, 82));
  SelectObject(dc, font_bold);
  SetTextColor(dc, RGB(248, 250, 248));
  DrawTextW(dc, en ? L"Enabled" : L"Disabled", -1, &g_disks_ui.enable_rc[unit], DT_SINGLELINE | DT_CENTER | DT_VCENTER);

  draw_round_box(dc, g_disks_ui.wp_rc[unit], 6, wp ? RGB(178, 108, 34) : RGB(188, 182, 168),
                 wp ? RGB(118, 68, 18) : RGB(122, 118, 108));
  SetTextColor(dc, wp ? RGB(255, 250, 240) : RGB(36, 36, 36));
  DrawTextW(dc, wp ? L"Write Protect: ON" : L"Write Protect: OFF", -1, &g_disks_ui.wp_rc[unit],
            DT_SINGLELINE | DT_CENTER | DT_VCENTER);

  draw_round_box(dc, g_disks_ui.insert_rc[unit], 6, RGB(228, 224, 214), RGB(120, 116, 108));
  SetTextColor(dc, RGB(28, 28, 30));
  DrawTextW(dc, L"Insert ADF...", -1, &g_disks_ui.insert_rc[unit], DT_SINGLELINE | DT_CENTER | DT_VCENTER);

  draw_round_box(dc, g_disks_ui.eject_rc[unit], 6, ins ? RGB(224, 216, 204) : RGB(176, 172, 164),
                 RGB(118, 114, 106));
  SetTextColor(dc, ins ? RGB(28, 28, 30) : RGB(102, 100, 96));
  DrawTextW(dc, L"Eject", -1, &g_disks_ui.eject_rc[unit], DT_SINGLELINE | DT_CENTER | DT_VCENTER);
}

LRESULT CALLBACK disks_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_PAINT: {
      PAINTSTRUCT ps{};
      HDC dc = BeginPaint(hwnd, &ps);
      RECT rc{};
      GetClientRect(hwnd, &rc);
      HDC mem = CreateCompatibleDC(dc);
      HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
      HGDIOBJ obmp = SelectObject(mem, bmp);
      // Warm Commodore 1084 ABS plastic cabinet shell background + molded 3D bevels
      HBRUSH bg = CreateSolidBrush(RGB(198, 191, 175));
      FillRect(mem, &rc, bg);
      DeleteObject(bg);

      RECT chin_rc{0, 374, rc.right, rc.bottom};
      HBRUSH chin_br = CreateSolidBrush(RGB(190, 184, 169));
      FillRect(mem, &chin_rc, chin_br);
      DeleteObject(chin_br);

      HPEN seam_dk = CreatePen(PS_SOLID, 1, RGB(142, 135, 123));
      HPEN seam_hi = CreatePen(PS_SOLID, 1, RGB(216, 210, 198));
      HGDIOBJ old_p = SelectObject(mem, seam_dk);
      MoveToEx(mem, 2, 374, nullptr);
      LineTo(mem, rc.right - 2, 374);
      SelectObject(mem, seam_hi);
      MoveToEx(mem, 2, 375, nullptr);
      LineTo(mem, rc.right - 2, 375);
      // Outer 1084 cabinet bevel
      HPEN cab_hi = CreatePen(PS_SOLID, 2, RGB(225, 220, 208));
      HPEN cab_lo = CreatePen(PS_SOLID, 2, RGB(120, 113, 101));
      SelectObject(mem, cab_hi);
      MoveToEx(mem, 1, rc.bottom - 2, nullptr);
      LineTo(mem, 1, 1);
      LineTo(mem, rc.right - 2, 1);
      SelectObject(mem, cab_lo);
      MoveToEx(mem, rc.right - 2, 1, nullptr);
      LineTo(mem, rc.right - 2, rc.bottom - 2);
      LineTo(mem, 1, rc.bottom - 2);
      SelectObject(mem, old_p);
      DeleteObject(seam_dk);
      DeleteObject(seam_hi);
      DeleteObject(cab_hi);
      DeleteObject(cab_lo);

      HFONT fbold = CreateFontW(-14, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
      HFONT fsm = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                              DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
      HFONT fmono = CreateFontW(-13, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                                FIXED_PITCH | FF_MODERN, L"Consolas");

      draw_floppy_bay(mem, 0, RECT{14, 12, rc.right - 14, 184}, fbold, fsm, fmono);
      draw_floppy_bay(mem, 1, RECT{14, 196, rc.right - 14, 368}, fbold, fsm, fmono);

      // Footer controls styled as 1084 chin push-buttons & Commodore accents.
      g_disks_ui.turbo_rc = {14, 384, 174, 416};
      g_disks_ui.mkadf_rc = {184, 384, 330, 416};
      g_disks_ui.swsearch_rc = {340, 384, rc.right - 14, 416};
      draw_round_box(mem, g_disks_ui.turbo_rc, 6,
                     g_cfg.turbo_floppy ? RGB(30, 92, 184) : RGB(171, 164, 150),
                     g_cfg.turbo_floppy ? RGB(18, 56, 120) : RGB(114, 108, 96));
      SelectObject(mem, fbold);
      SetBkMode(mem, TRANSPARENT);
      SetTextColor(mem, g_cfg.turbo_floppy ? RGB(250, 252, 255) : RGB(36, 33, 29));
      DrawTextW(mem, g_cfg.turbo_floppy ? L"Turbo Floppy: ON" : L"Turbo Floppy: OFF", -1,
                &g_disks_ui.turbo_rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER);

      draw_round_box(mem, g_disks_ui.mkadf_rc, 6, RGB(219, 212, 198), RGB(120, 113, 101));
      SetTextColor(mem, RGB(36, 33, 29));
      DrawTextW(mem, L"New Blank ADF...", -1, &g_disks_ui.mkadf_rc, DT_SINGLELINE | DT_CENTER | DT_VCENTER);

      draw_round_box(mem, g_disks_ui.swsearch_rc, 6, RGB(44, 118, 64), RGB(26, 78, 40));
      SetTextColor(mem, RGB(248, 252, 248));
      DrawTextW(mem, L"Software Search && Download...", -1, &g_disks_ui.swsearch_rc,
                DT_SINGLELINE | DT_CENTER | DT_VCENTER);

      DeleteObject(fbold);
      DeleteObject(fsm);
      DeleteObject(fmono);
      BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
      SelectObject(mem, obmp);
      DeleteObject(bmp);
      DeleteDC(mem);
      EndPaint(hwnd, &ps);
      return 0;
    }
    case WM_SETCURSOR: {
      if (LOWORD(lp) == HTCLIENT) {
        POINT pt{};
        GetCursorPos(&pt);
        ScreenToClient(hwnd, &pt);
        bool hand = PtInRect(&g_disks_ui.turbo_rc, pt) || PtInRect(&g_disks_ui.mkadf_rc, pt) ||
                    PtInRect(&g_disks_ui.swsearch_rc, pt);
        for (int u = 0; u < 2; ++u) {
          if (PtInRect(&g_disks_ui.enable_rc[u], pt) || PtInRect(&g_disks_ui.wp_rc[u], pt) ||
              PtInRect(&g_disks_ui.insert_rc[u], pt) || PtInRect(&g_disks_ui.eject_rc[u], pt)) {
            hand = true;
          }
        }
        if (hand) {
          SetCursor(LoadCursor(nullptr, IDC_HAND));
          return TRUE;
        }
      }
      return DefWindowProcW(hwnd, msg, wp, lp);
    }
    case WM_LBUTTONDOWN: {
      POINT pt{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
      for (int u = 0; u < 2; ++u) {
        if (PtInRect(&g_disks_ui.enable_rc[u], pt)) {
          do_toggle_floppy_enable(u);
          return 0;
        }
        if (PtInRect(&g_disks_ui.wp_rc[u], pt)) {
          do_toggle_floppy_wp(u);
          return 0;
        }
        if (PtInRect(&g_disks_ui.insert_rc[u], pt)) {
          auto p = open_file(hwnd, L"Amiga Disk / Archive (*.adf;*.dms;*.zip;*.lha;*.lhz;*.lzh)\0*.adf;*.dms;*.zip;*.lha;*.lhz;*.lzh\0All files\0*.*\0");
          if (!p.empty()) do_insert_adf(u, p, false);
          return 0;
        }
        if (PtInRect(&g_disks_ui.eject_rc[u], pt)) {
          do_eject_adf(u);
          return 0;
        }
      }
      if (PtInRect(&g_disks_ui.turbo_rc, pt)) {
        g_cfg.turbo_floppy = !g_cfg.turbo_floppy;
        if (g_mac) g_mac->set_turbo_floppy(g_cfg.turbo_floppy);
        check_turbo_menu();
        save_roms();
        InvalidateRect(hwnd, nullptr, FALSE);
        if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
        return 0;
      }
      if (PtInRect(&g_disks_ui.mkadf_rc, pt)) {
        HMENU pm = CreatePopupMenu();
        AppendMenuW(pm, MF_STRING, kIdMkAdf, L"Create OFS 3.5\" Disc Blank (880 KB DD)...");
        AppendMenuW(pm, MF_STRING, kIdMkAdfFfs, L"Create FFS 3.5\" Disc Blank (880 KB DD)...");
        AppendMenuW(pm, MF_STRING, kIdMkAdfHdFfs, L"Create HD 1.4 FFS Floppy Blank (1.76 MB HD)...");
        AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(pm, MF_STRING, kIdPfsMountDisk, L"Mount PFS3 File System Install Disk (DF0:)...");
        AppendMenuW(pm, MF_STRING, kIdPfsMountFullLha, L"Mount Full PFS3 v5.3 Distribution (.LHA in DF1:)...");
        POINT anchor{g_disks_ui.mkadf_rc.left, g_disks_ui.mkadf_rc.bottom};
        ClientToScreen(hwnd, &anchor);
        int chosen = static_cast<int>(TrackPopupMenu(
            pm, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, anchor.x, anchor.y, 0, hwnd, nullptr));
        DestroyMenu(pm);
        if (chosen == kIdMkAdf) do_create_blank_adf(hwnd, a500::AdfKind::Ofs, false);
        else if (chosen == kIdMkAdfFfs) do_create_blank_adf(hwnd, a500::AdfKind::Ffs, false);
        else if (chosen == kIdMkAdfHdFfs) do_create_blank_adf(hwnd, a500::AdfKind::Ffs, true);
        else if (chosen > 0 && g_hwnd) SendMessageW(g_hwnd, WM_COMMAND, static_cast<WPARAM>(chosen), 0);
        return 0;
      }
      if (PtInRect(&g_disks_ui.swsearch_rc, pt)) {
        open_software_search(g_hwnd ? g_hwnd : hwnd);
        return 0;
      }
      return 0;
    }
    case WM_DROPFILES: {
      HDROP hd = reinterpret_cast<HDROP>(wp);
      POINT pt{};
      DragQueryPoint(hd, &pt);
      int target = PtInRect(&g_disks_ui.bay_rc[1], pt) ? 1 : (pt.y >= 190 ? 1 : 0);
      handle_dropped_files(hwnd, hd, target);
      return 0;
    }
    case WM_CLOSE:
      ShowWindow(hwnd, SW_HIDE);
      return 0;
    default:
      return DefWindowProcW(hwnd, msg, wp, lp);
  }
}

void open_disks_window(HWND owner) {
  if (g_disks_wnd) {
    ShowWindow(g_disks_wnd, SW_SHOW);
    SetForegroundWindow(g_disks_wnd);
    g_disks_last_sig = 0;
    InvalidateRect(g_disks_wnd, nullptr, FALSE);
    return;
  }
  static bool registered = false;
  if (!registered) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = disks_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"A500DisksWnd";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(198, 191, 175));
    RegisterClassW(&wc);
    registered = true;
  }
  RECT wr{0, 0, 594, 428};
  const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
  AdjustWindowRect(&wr, style, FALSE);
  g_disks_wnd = CreateWindowExW(WS_EX_TOOLWINDOW, L"A500DisksWnd", L"Amiga 3.5\" Floppy Drives (DF0: & DF1:)",
                                style, CW_USEDEFAULT, CW_USEDEFAULT, wr.right - wr.left, wr.bottom - wr.top,
                                owner, nullptr, GetModuleHandleW(nullptr), nullptr);
  DragAcceptFiles(g_disks_wnd, TRUE);
  g_disks_last_sig = 0;
  ShowWindow(g_disks_wnd, SW_SHOW);
}

void paint(HWND hwnd) {
  PAINTSTRUCT ps;
  HDC dc = BeginPaint(hwnd, &ps);
  RECT rc;
  GetClientRect(hwnd, &rc);
  if (!g_mac) {
    EndPaint(hwnd, &ps);
    return;
  }
  DisplayGeom g = compute_display_geom(rc.right, rc.bottom);
  HDC mem = CreateCompatibleDC(dc);
  HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
  HGDIOBJ oldbmp = SelectObject(mem, bmp);
  HBRUSH bg = CreateSolidBrush(RGB(18, 18, 20));
  FillRect(mem, &rc, bg);
  DeleteObject(bg);

  const int crt_w = std::max(1, static_cast<int>(g.screen_client.right - g.screen_client.left));
  const int crt_h = std::max(1, static_cast<int>(g.screen_client.bottom - g.screen_client.top));
  g_scaled.resize(static_cast<size_t>(crt_w) * static_cast<size_t>(crt_h));
  if (g_startup_screen) {
    const double t_sec = static_cast<double>(GetTickCount64() - g_startup_t0_ms) * 0.001;
    a500::splash::render_boing_startup_screen(
        dc, g_scaled.data(), crt_w, crt_h, machine_title(g_cfg), t_sec,
        g_startup_btn_hover, g_startup_btn_crt_rc);
  } else if (!g_mac->powered()) {
    std::fill(g_scaled.begin(), g_scaled.end(), 0xFF0A0B0Cu);
  } else if (g_mac->showing_rtg_output()) {
    a500::resample_box(g_mac->framebuffer(), g_mac->fb_width(), g_mac->fb_height(),
                       g_scaled.data(), crt_w, crt_h, &g_resample_scratch);
  } else if (!picture_dirty() && g_mac->aaa_active() && g_mac->aaa_chipset().display_active()) {
    a500::resample_box(g_mac->framebuffer(), g_mac->fb_width(), g_mac->fb_height(),
                       g_scaled.data(), crt_w, crt_h, &g_resample_scratch);
  } else if (!picture_dirty()) {
    const auto& cs = g_mac->chipset();
    a500::resample_box(cs.framebuffer(), cs.fb_width(), cs.fb_height(),
                       g_scaled.data(), crt_w, crt_h, &g_resample_scratch);
  } else {
    const uint32_t* fb = g_mac->framebuffer();
    int fb_w = g_mac->fb_width();
    int fb_h = g_mac->fb_height();
    bool used_gpu = false;
    if (!g_d3d_tried) {
      g_d3d_tried = true;
      g_d3d.init();
    }
    if (g_d3d.ready()) {
      g_present.resize(static_cast<size_t>(fb_w) * static_cast<size_t>(fb_h));
      used_gpu = g_d3d.process(fb, g_present.data(), fb_w, fb_h, g_mac->frame(), g_video);
    }
    if (!used_gpu) {
      if (fb_w > 800) {
        g_pre_fx.resize(768u * 576u);
        a500::resample_box(fb, fb_w, fb_h, g_pre_fx.data(), 768, 576, &g_resample_scratch);
        fb = g_pre_fx.data();
        fb_w = 768;
        fb_h = 576;
      }
      g_present.resize(static_cast<size_t>(fb_w) * static_cast<size_t>(fb_h));
      g_vproc.process(fb, g_present.data(), fb_w, fb_h, g_mac->frame(), g_video);
    }
    a500::resample_box(g_present.data(), fb_w, fb_h,
                       g_scaled.data(), crt_w, crt_h, &g_resample_scratch);
  }

  const uint32_t* blit_px = g_scaled.data();
  int blit_w = crt_w;
  int blit_h = crt_h;
  if (g_video.bezel) {
    g_bezel_out.resize(static_cast<size_t>(g.dst_w) * static_cast<size_t>(g.dst_h));
    const bool flap_open = (g_fx != nullptr && IsWindowVisible(g_fx) != FALSE);
    g_bezel.compose(g_scaled.data(), g_bezel_out.data(), g.bezel, flap_open, g_mac->power_led(),
                    g_mac->showing_rtg_output(), g_mac->rtg_active(), g_mac->showing_rpi_direct(),
                    g_mac->showing_pc_bridge());
    blit_px = g_bezel_out.data();
    blit_w = g.dst_w;
    blit_h = g.dst_h;
  }

  BITMAPINFO bmi{};
  bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bmi.bmiHeader.biWidth = blit_w;
  bmi.bmiHeader.biHeight = -blit_h;
  bmi.bmiHeader.biPlanes = 1;
  bmi.bmiHeader.biBitCount = 32;
  bmi.bmiHeader.biCompression = BI_RGB;
  SetStretchBltMode(mem, COLORONCOLOR);
  StretchDIBits(mem, g.dst_x, g.dst_y, blit_w, blit_h, 0, 0, blit_w, blit_h, blit_px,
                &bmi, DIB_RGB_COLORS, SRCCOPY);

  // Render RTG Video Output status badge / NO RTG SIGNAL OSD / Video Input Switch OSD on monitor screen
  if (!g_startup_screen && g_mac->powered()) {
    static HFONT s_osd_font = CreateFontW(-13, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                          DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                          CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    static HFONT s_osd_sub  = CreateFontW(-12, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                          DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                          CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HGDIOBJ old_f = SelectObject(mem, s_osd_font);
    SetBkMode(mem, TRANSPARENT);
    if (g_mac->showing_rtg_output() && !g_mac->rtg_active()) {
      const int box_w = std::min<int>(440, crt_w - 24);
      const int box_h = 104;
      const int bx = g.screen_client.left + (crt_w - box_w) / 2;
      const int by = g.screen_client.top + (crt_h - box_h) / 2;
      RECT brc{bx, by, bx + box_w, by + box_h};
      draw_round_box(mem, brc, 8, RGB(22, 28, 38), RGB(56, 175, 220));
      SetTextColor(mem, RGB(110, 230, 255));
      RECT t1{bx + 12, by + 14, bx + box_w - 12, by + 36};
      DrawTextW(mem, L"1084 MONITOR \u2014 RTG DIGITAL VIDEO INPUT", -1, &t1, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
      SetTextColor(mem, RGB(245, 210, 120));
      RECT t2{bx + 12, by + 40, bx + box_w - 12, by + 62};
      DrawTextW(mem, L"NO RTG GRAPHICS CARD INSTALLED", -1, &t2, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
      SelectObject(mem, s_osd_sub);
      SetTextColor(mem, RGB(188, 196, 206));
      RECT t3{bx + 12, by + 66, bx + box_w - 12, by + 92};
      DrawTextW(mem, L"Click the INPUT button on the bottom bezel to return to AMIGA RGB", -1, &t3,
                DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    } else if (g_mac->showing_rtg_output() && g_mac->rtg_active()) {
      std::wstring pill_txt = widen(g_mac->active_video_output_label());
      SelectObject(mem, s_osd_sub);
      SIZE tsz{};
      GetTextExtentPoint32W(mem, pill_txt.c_str(), static_cast<int>(pill_txt.size()), &tsz);
      const int pw = std::min<int>(crt_w - 16, tsz.cx + 28);
      const int ph = 22;
      const int px = g.screen_client.right - pw - 8;
      const int py = g.screen_client.top + 8;
      RECT prc{px, py, px + pw, py + ph};
      draw_round_box(mem, prc, 6, RGB(20, 26, 34), RGB(48, 190, 230));
      draw_lamp(mem, px + 6, py + 5, 12, RGB(30, 200, 245), RGB(180, 250, 255));
      SetTextColor(mem, RGB(215, 245, 255));
      RECT trc{px + 22, py, px + pw - 6, py + ph};
      DrawTextW(mem, pill_txt.c_str(), -1, &trc, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    }
    if (GetTickCount64() < g_video_input_osd_until_ms && !g_video_input_osd_text.empty()) {
      SelectObject(mem, s_osd_font);
      std::wstring banner = L"MONITOR INPUT: " + g_video_input_osd_text;
      SIZE bsz{};
      GetTextExtentPoint32W(mem, banner.c_str(), static_cast<int>(banner.size()), &bsz);
      const int bw = std::min<int>(crt_w - 20, bsz.cx + 32);
      const int bh = 28;
      const int bx = g.screen_client.left + (crt_w - bw) / 2;
      const int by = g.screen_client.top + 36;
      RECT brc{bx, by, bx + bw, by + bh};
      const bool is_rtg = g_mac->showing_rtg_output();
      draw_round_box(mem, brc, 6, RGB(24, 28, 34), is_rtg ? RGB(56, 210, 248) : RGB(72, 224, 96));
      SetTextColor(mem, is_rtg ? RGB(150, 242, 255) : RGB(160, 250, 170));
      DrawTextW(mem, banner.c_str(), -1, &brc, DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    }
    SelectObject(mem, old_f);
  }
  if (g_status_bar) {
    const int view_h = g.view_h;
    RECT br{0, view_h, rc.right, rc.bottom};
    HBRUSH barbr = CreateSolidBrush(RGB(32, 32, 36));
    FillRect(mem, &br, barbr);
    DeleteObject(barbr);
    SetBkMode(mem, TRANSPARENT);
    SetTextColor(mem, RGB(210, 210, 206));
    int led = g_mac->power_led();
    COLORREF core = RGB(18, 32, 18);
    COLORREF hot = RGB(40, 60, 40);
    if (led == 2) {
      core = RGB(40, 180, 55);
      hot = RGB(190, 255, 180);
    } else if (led == 1) {
      core = RGB(16, 70, 28);
      hot = RGB(50, 110, 60);
    }
    draw_lamp(mem, 8, view_h + 8, 16, core, hot);
    TextOutW(mem, 28, view_h + 8, L"PWR", 3);
    int x = 70;
    for (int i = 0; i < 4; ++i) {
      if (!g_mac->floppy_enabled(i)) continue;
      bool on = g_mac->floppy_led(i);
      wchar_t lab[8];
      wsprintfW(lab, L"DF%d", i);
      draw_lamp(mem, x, view_h + 8, 16, on ? RGB(180, 40, 20) : RGB(48, 18, 14),
                on ? RGB(255, 180, 120) : RGB(80, 40, 30));
      TextOutW(mem, x + 18, view_h + 8, lab, 3);
      x += 58;
    }
    bool hd_present = false;
    bool hd_on = false;
    for (int i = 0; i < g_mac->max_hd_units(); ++i) {
      if (g_mac->hd_present(i)) hd_present = true;
      if (g_mac->hd_led(i)) hd_on = true;
    }
    COLORREF hd_core = hd_on ? RGB(220, 155, 20)
                       : hd_present ? RGB(54, 40, 14)
                                    : RGB(28, 24, 18);
    COLORREF hd_hot = hd_on ? RGB(255, 240, 150)
                      : hd_present ? RGB(95, 74, 30)
                                   : RGB(52, 46, 36);
    draw_lamp(mem, x, view_h + 8, 16, hd_core, hd_hot);
    TextOutW(mem, x + 18, view_h + 8, L"HD", 2);
    x += 52;
    if (g_mac->max_hd_units() >= 2 && g_mac->hd_present(1)) {
      bool on = g_mac->hd_led(1);
      draw_lamp(mem, x, view_h + 8, 16, on ? RGB(220, 155, 20) : RGB(54, 40, 14),
                on ? RGB(255, 240, 150) : RGB(95, 74, 30));
      TextOutW(mem, x + 18, view_h + 8, L"HD1", 3);
      x += 58;
    }
    if (cdrom_model_ok() && g_cfg.cdrom_enabled) {
      bool cd_on = g_mac->cdrom_led();
      bool cd_in = g_mac->cdrom_inserted();
      draw_lamp(mem, x, view_h + 8, 16,
                cd_on ? RGB(40, 215, 165) : cd_in ? RGB(24, 78, 62) : RGB(22, 34, 32),
                cd_on ? RGB(190, 255, 235) : cd_in ? RGB(60, 130, 108) : RGB(44, 62, 58));
      TextOutW(mem, x + 18, view_h + 8, L"CD", 2);
      x += 50;
    }
    if (g_cfg.turbo_floppy || g_cfg.turbo_hd) {
      bool warp = g_mac->turbo_io_active();
      draw_lamp(mem, x, view_h + 8, 16, warp ? RGB(20, 175, 225) : RGB(16, 48, 60),
                warp ? RGB(170, 245, 255) : RGB(36, 90, 110));
      TextOutW(mem, x + 18, view_h + 8, L"TURBO", 5);
      x += 76;
    }
    if (g_mac->is_prototype()) {
      draw_lamp(mem, x, view_h + 8, 16, RGB(230, 82, 34), RGB(255, 200, 145));
      SetTextColor(mem, RGB(255, 185, 110));
      TextOutW(mem, x + 18, view_h + 8, L"PROTOTYPE", 9);
      SetTextColor(mem, RGB(210, 210, 206));
      x += 102;
    }
    {
      const bool rtg_out = g_mac->showing_rtg_output();
      draw_lamp(mem, x, view_h + 8, 16,
                rtg_out ? RGB(30, 195, 240) : RGB(36, 155, 52),
                rtg_out ? RGB(175, 248, 255) : RGB(150, 245, 160));
      TextOutW(mem, x + 18, view_h + 8, rtg_out ? L"RTG" : L"RGB", 3);
      x += 54;
    }
    std::wstring cpu = widen(g_mac->cpu_label());
    auto memsize = [](wchar_t* dst, int kb) {
      if (kb >= 1024 && (kb % 1024) == 0) wsprintfW(dst, L"%dM", kb / 1024);
      else wsprintfW(dst, L"%dK", kb);
    };
    wchar_t chip[16], slow[16], fast[16], local[16], mems[96];
    memsize(chip, g_mac->chip_kb());
    memsize(slow, g_mac->slow_kb());
    memsize(fast, g_mac->fast_kb());
    memsize(local, g_mac->cpu_local_kb());
    wsprintfW(mems, L"Chip %s  Slow %s  Fast %s  CPU %s", chip, slow, fast, local);
    SIZE sz{};
    GetTextExtentPoint32W(mem, mems, lstrlenW(mems), &sz);
    TextOutW(mem, rc.right - sz.cx - 10, view_h + 8, mems, lstrlenW(mems));
    RECT label{x + 8, view_h + 8, rc.right - sz.cx - 22, rc.bottom};
    if (label.right > label.left)
      DrawTextW(mem, cpu.c_str(), static_cast<int>(cpu.size()), &label, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
  }
  BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
  SelectObject(mem, oldbmp);
  DeleteObject(bmp);
  DeleteDC(mem);
  EndPaint(hwnd, &ps);
}

void apply_model_factory_defaults(int id) {
  g_active_model_id = id;
  g_cfg = a500::Config{};
  g_cfg.ntsc = false;  // Default to PAL (50 Hz) for all models
  g_cfg.boot_rom = resolve_asset("roms/guru/gururomgvp.bin");
  g_cfg.a530_rom = resolve_asset("roms/guru/gururomgvp.bin");
  g_cfg.side = 2;
  g_cfg.gvp_ram_mb = 0;
  g_cfg.cdrom_enabled = false;
  if (id != kIdModelCDTV && id != kIdModelCD32) {
    g_cfg.df0_enabled = true;
  }
  if (id == kIdModelA1000Boot) {
    g_cfg.a1000 = true;
    g_cfg.slow_ram = false;
    g_cfg.kickstart = resolve_asset("roms/kick_a1000_boot.rom", "kick_a1000_boot.rom");
  } else if (id == kIdModelA1000) {
    g_cfg.a1000 = true;
    g_cfg.slow_ram = false;
    g_cfg.kickstart = resolve_asset("roms/kick11.rom", "kick11.rom");
  } else if (id == kIdModelA500_12) {
    g_cfg.slow_ram = true;
    g_cfg.kickstart = resolve_asset("roms/kick12.rom", "kick12.rom");
  } else if (id == kIdModelA500) {
    g_cfg.slow_ram = true;
    g_cfg.kickstart = resolve_asset("roms/kick13.rom", "kick13.rom");
  } else if (id == kIdModelA500HD8) {
    g_cfg.slow_ram = true;
    g_cfg.side = 0;
    g_cfg.gvp_ram_mb = 2;
    g_cfg.kickstart = resolve_asset("roms/kick13.rom", "kick13.rom");
    g_cfg.boot_rom = resolve_asset("roms/guru/gururomgvp.bin");
    g_cfg.hdf = resolve_asset("disks/a500_hd8plus.hdf", "disks/hd8plus.hdf");
  } else if (id == kIdModelA500A530) {
    g_cfg.a500_plus = true;
    g_cfg.slow_ram = false;
    g_cfg.side = 1;
    g_cfg.fpu = true;
    g_cfg.a530_ram_mb = 4;
    g_cfg.kickstart = resolve_asset("roms/kick205.rom", "kick205.rom");
    g_cfg.a530_rom = resolve_asset("roms/guru/gururomgvp.bin");
    g_cfg.hdf = resolve_asset("disks/a500_a530.hdf", "disks/a530.hdf");
  } else if (id == kIdModelA500Plus) {
    g_cfg.a500_plus = true;
    g_cfg.slow_ram = false;
    g_cfg.kickstart = resolve_asset("roms/kick204.rom", "kick204.rom");
  } else if (id == kIdModelA600) {
    g_cfg.a600 = true;
    g_cfg.slow_ram = false;
    g_cfg.kickstart = resolve_asset("roms/kick205.rom", "kick205.rom");
  } else if (id == kIdModelA600HD) {
    g_cfg.a600 = true;
    g_cfg.slow_ram = false;
    g_cfg.kickstart = resolve_asset("roms/kick205.rom", "kick205.rom");
    g_cfg.hdf = resolve_asset("disks/a600hd-40mb.hdf");
  } else if (id == kIdModelA1200_30) {
    g_cfg.a1200 = true;
    g_cfg.slow_ram = false;
    g_cfg.kickstart = resolve_asset("roms/kick30_a1200.rom", "kick30_a1200.rom");
    g_cfg.df0_enabled = true;
  } else if (id == kIdModelA1200) {
    g_cfg.a1200 = true;
    g_cfg.slow_ram = false;
    g_cfg.kickstart = resolve_asset("roms/kick31_a1200.rom", "kick31_a1200.rom");
    g_cfg.df0_enabled = true;
  } else if (id == kIdModelA1200HD) {
    g_cfg.a1200 = true;
    g_cfg.slow_ram = false;
    g_cfg.kickstart = resolve_asset("roms/kick31_a1200.rom", "kick31_a1200.rom");
    g_cfg.df0_enabled = true;
    g_cfg.hdf = resolve_asset("disks/a1200hd-40mb.hdf");
  } else if (id == kIdModelCDTV) {
    g_cfg.cdtv = true;
    g_cfg.slow_ram = false;
    g_cfg.kickstart = resolve_asset("roms/kick13.rom", "kick13.rom");
    g_cfg.ext_rom = resolve_asset("roms/cdtv_ext.rom", "cdtv_ext.rom");
    if (g_cfg.ext_rom.empty()) g_cfg.ext_rom = resolve_asset("roms/cdtv.rom", "cdtv.rom");
    g_cfg.cdtv_sram = ini_path("cdtv_sram.bin");
    g_cfg.df0_enabled = false;
    g_cfg.df1_enabled = false;
    g_cfg.cdrom_enabled = true;
  } else if (id == kIdModelCD32) {
    g_cfg.cd32 = true;
    g_cfg.cd32_ext_floppy = false;
    g_cfg.slow_ram = false;
    g_cfg.kickstart = resolve_asset("roms/kick31_a1200.rom", "kick31_a1200.rom");
    if (g_cfg.kickstart.empty()) {
      g_cfg.kickstart = resolve_asset("roms/kick31_cd32.rom", "kick31_cd32.rom");
    }
    g_cfg.ext_rom = resolve_asset("roms/cd32_ext.rom", "cd32_ext.rom");
    g_cfg.cd32_nvram = ini_path("cd32_nvram.bin");
    g_cfg.drives = 1;
    g_cfg.df0_enabled = false;
    g_cfg.df1_enabled = false;
    g_cfg.cdrom_enabled = true;
  } else if (id == kIdModelA3000) {
    g_cfg.a3000 = 1;
    g_cfg.a3000_mhz = 25;
    g_cfg.a3000_chip_mb = 2;
    g_cfg.a3000_ram_mb = 16;
    g_cfg.amber = true;
    g_cfg.hd_floppy = true;
    g_cfg.slow_ram = false;
    g_cfg.kickstart = resolve_asset("roms/kick204.rom", "kick204.rom");
    g_cfg.boot_rom = resolve_asset("roms/guru/gururomgvp.bin");
    g_cfg.df0_enabled = true;
    g_cfg.hdf = resolve_asset("disks/a3000_wb20.hdf", "disks/a3000_hd60.hdf");
    g_cfg.cdrom_enabled = true;
  } else if (id == kIdModelA3000_31) {
    g_cfg.a3000 = 1;
    g_cfg.a3000_mhz = 25;
    g_cfg.a3000_chip_mb = 2;
    g_cfg.a3000_ram_mb = 16;
    g_cfg.amber = true;
    g_cfg.hd_floppy = true;
    g_cfg.slow_ram = false;
    g_cfg.kickstart = resolve_asset("roms/kick204.rom", "kick204.rom");
    g_cfg.boot_rom = resolve_asset("roms/guru/gururomgvp.bin");
    g_cfg.df0_enabled = true;
    g_cfg.hdf = resolve_asset("disks/a3000_wb31.hdf", "disks/a3000_wb31_hd60.hdf");
    g_cfg.cdrom_enabled = true;
  } else if (id == kIdModelA3000T) {
    g_cfg.a3000 = 2;
    g_cfg.a3000_mhz = 33;
    g_cfg.a3000_chip_mb = 2;
    g_cfg.a3000_ram_mb = 16;
    g_cfg.amber = true;
    g_cfg.hd_floppy = true;
    g_cfg.slow_ram = false;
    g_cfg.kickstart = resolve_asset("roms/kick204.rom", "kick204.rom");
    g_cfg.boot_rom = resolve_asset("roms/guru/gururomgvp.bin");
    g_cfg.df0_enabled = true;
    g_cfg.hdf = resolve_asset("disks/a3000t_wb20.hdf", "disks/a3000_hd60.hdf");
    g_cfg.cdrom_enabled = true;
  } else if (id == kIdModelA3000T40) {
    g_cfg.a3000 = 3;
    g_cfg.a3000_mhz = 25;
    g_cfg.a3000_chip_mb = 2;
    g_cfg.a3000_ram_mb = 16;
    g_cfg.amber = true;
    g_cfg.hd_floppy = true;
    g_cfg.slow_ram = false;
    g_cfg.kickstart = resolve_asset("roms/kick204.rom", "kick204.rom");
    g_cfg.boot_rom = resolve_asset("roms/guru/gururomgvp.bin");
    g_cfg.df0_enabled = true;
    g_cfg.hdf = resolve_asset("disks/a3000t40_wb31.hdf", "disks/a3000_wb31_hd60.hdf");
    g_cfg.cdrom_enabled = true;
  } else if (id == kIdModelA3000UX) {
    g_cfg.a3000 = 4;
    g_cfg.a3000_mhz = 25;
    g_cfg.a3000_chip_mb = 2;
    g_cfg.a3000_ram_mb = 16;
    g_cfg.amber = true;
    g_cfg.hd_floppy = true;
    g_cfg.tiga = true;
    g_cfg.a2090 = true;
    g_cfg.a2630 = true;
    g_cfg.slow_ram = false;
    g_cfg.gvp_ram_mb = 4;
    g_cfg.kickstart = resolve_asset("roms/kick204.rom", "kick204.rom");
    g_cfg.boot_rom = resolve_asset("roms/guru/gururomgvp.bin");
    g_cfg.df0_enabled = true;
    g_cfg.hdf = resolve_asset("disks/a3000ux_amix.hdf");
    g_cfg.cdrom_enabled = true;
  } else if (id == kIdModelA3500) {
    g_cfg.a3000 = 5;
    g_cfg.a3000_mhz = 25;
    g_cfg.a3000_chip_mb = 2;
    g_cfg.a3000_ram_mb = 4;
    g_cfg.amber = true;
    g_cfg.hd_floppy = false;
    g_cfg.slow_ram = false;
    g_cfg.kickstart = resolve_asset("roms/kick204.rom", "kick204.rom");
    g_cfg.boot_rom = resolve_asset("roms/guru/gururomgvp.bin");
    g_cfg.df0_enabled = true;
    g_cfg.hdf = resolve_asset("disks/a3500_wb20.hdf", "disks/a3000_hd60.hdf");
    g_cfg.cdrom_enabled = true;
  } else if (id == kIdModelA1500) {
    g_cfg.a1500 = true;
    g_cfg.slow_ram = false;
    g_cfg.drives = 2;
    g_cfg.df0_enabled = true;
    g_cfg.df1_enabled = true;
    g_cfg.kickstart = resolve_asset("roms/kick13.rom", "kick13.rom");
  } else if (id == kIdModelA2000HD) {
    g_cfg.a2000 = true;
    g_cfg.slow_ram = false;
    g_cfg.side = 0;
    g_cfg.gvp_ram_mb = 2;
    g_cfg.drives = 1;
    g_cfg.df0_enabled = true;
    g_cfg.df1_enabled = false;
    g_cfg.kickstart = resolve_asset("roms/kick13.rom", "kick13.rom");
    g_cfg.boot_rom = resolve_asset("roms/guru/gururomgvp.bin");
    g_cfg.hdf = resolve_asset("disks/a2000hd.hdf", "disks/hd8plus.hdf");
  } else if (id >= kIdModelA2500A_20 && id <= kIdModelA2500B_30) {
    g_cfg.a2500 = (id == kIdModelA2500B_20 || id == kIdModelA2500B_30) ? 2 : 1;
    g_cfg.a2500_cpu = (id == kIdModelA2500A_30 || id == kIdModelA2500B_30) ? 1 : 0;
    g_cfg.slow_ram = false;
    g_cfg.side = 0;
    g_cfg.gvp_ram_mb = 0;
    g_cfg.drives = 1;
    g_cfg.df0_enabled = true;
    g_cfg.df1_enabled = false;
    g_cfg.kickstart = (g_cfg.a2500 == 2) ? resolve_asset("roms/kick204.rom", "kick204.rom")
                                         : resolve_asset("roms/kick13.rom", "kick13.rom");
    g_cfg.boot_rom = resolve_asset("roms/guru/gururomgvp.bin");
    if (id == kIdModelA2500A_20) g_cfg.hdf = resolve_asset("disks/a2500a_020.hdf", "disks/hd8plus.hdf");
    else if (id == kIdModelA2500A_30) g_cfg.hdf = resolve_asset("disks/a2500a_030.hdf", "disks/hd8plus.hdf");
    else if (id == kIdModelA2500B_20) g_cfg.hdf = resolve_asset("disks/a2500b_020.hdf", "disks/a600hd-40mb.hdf");
    else g_cfg.hdf = resolve_asset("disks/a2500b_030.hdf", "disks/a600hd-40mb.hdf");
  } else if (id == kIdModelA2500UX) {
    g_cfg.a2500 = 3;
    g_cfg.a2500_cpu = 1;
    g_cfg.a2090 = true;
    g_cfg.a2630 = true;
    g_cfg.slow_ram = false;
    g_cfg.side = 0;
    g_cfg.gvp_ram_mb = 4;
    g_cfg.drives = 1;
    g_cfg.df0_enabled = true;
    g_cfg.df1_enabled = false;
    g_cfg.kickstart = resolve_asset("roms/kick204.rom", "kick204.rom");
    g_cfg.boot_rom = resolve_asset("roms/guru/gururomgvp.bin");
    g_cfg.hdf = resolve_asset("disks/a2500ux_amix.hdf");
  } else if (id == kIdModelA4000_030 || id == kIdModelA4000_040 || id == kIdModelA4000T) {
    g_cfg.a4000 = (id == kIdModelA4000_030) ? 1 : (id == kIdModelA4000_040 ? 2 : 3);
    g_cfg.a4000_ram_mb = 16;
    g_cfg.hd_floppy = true;
    g_cfg.slow_ram = false;
    if (id == kIdModelA4000T) {
      g_cfg.kickstart = resolve_asset("roms/kick31_a4000.rom", "roms/kick31_a4000t.rom");
    } else {
      g_cfg.kickstart = resolve_asset("roms/kick31_a4000.rom", "roms/kick30_a4000.rom");
    }
    if (g_cfg.kickstart.empty()) {
      g_cfg.kickstart = resolve_asset("roms/kick31_a1200.rom", "kick31_a1200.rom");
    }
    g_cfg.df0_enabled = true;
    if (id == kIdModelA4000_030) g_cfg.hdf = resolve_asset("disks/a4000_030_wb31.hdf", "disks/a1200hd-40mb.hdf");
    else if (id == kIdModelA4000_040) g_cfg.hdf = resolve_asset("disks/a4000_040_wb31.hdf", "disks/a1200hd-40mb.hdf");
    else g_cfg.hdf = resolve_asset("disks/a4000t_wb31.hdf", "disks/a1200hd-40mb.hdf");
  } else if (id == kIdModelWalker) {
    g_cfg.walker = true;
    g_cfg.walker_cpu_mhz = 33;
    g_cfg.walker_ram_mb = 8;
    g_cfg.walker_fpu = true;
    g_cfg.hd_floppy = true;
    g_cfg.slow_ram = false;
    g_cfg.drives = 1;
    g_cfg.df0_enabled = true;
    g_cfg.df1_enabled = false;
    g_cfg.cdrom_enabled = true;
    g_cfg.kickstart = resolve_asset("roms/kick32_walker.rom", "roms/amiga-os-320-walker.rom");
    if (g_cfg.kickstart.empty()) {
      g_cfg.kickstart = resolve_asset("roms/kick31_a1200.rom", "kick31_a1200.rom");
    }
    g_cfg.hdf = resolve_asset("disks/walker_hd.hdf", "disks/a1200hd-40mb.hdf");
  } else if (id == kIdModelA1200HDPiStorm) {
    g_cfg.a1200 = true;
    g_cfg.slow_ram = false;
    g_cfg.df0_enabled = true;
    g_cfg.kickstart = resolve_asset("roms/kick31_a1200.rom", "kick31_a1200.rom");
    g_cfg.hdf = resolve_asset("disks/a1200hd_pistorm.hdf", "disks/a1200hd-40mb.hdf");
    g_cfg.misc_proc_card = 218;  // PiStorm32-Lite (A1200 Trapdoor FPGA + RPi 3A+ 2GB WiFi / Emu68 v1.1.0 68040 JIT @ 100 MHz)
    g_cfg.misc_proc_mhz = 100;
    g_cfg.misc_proc_ram_mb = 256;
    g_cfg.misc_proc_fpu = true;
    g_cfg.rtg_card = static_cast<int>(a500::RtgCardId::PiStormVideoCore);
    g_cfg.net_card = static_cast<int>(a500::NetworkCardId::PiStormRpiWifi);
    g_cfg.audio_card = 136;      // PiStorm Pi-AHI 16-bit 48kHz Audio
    g_cfg.scsi_card = 229;       // PiStorm Broadcom SDHC / PiSCSI (brcm-sdhc.device / pi-scsi.device)
    std::string sd_img = resolve_asset("disks/pistorm_rpi3aplus_sdcard.img");
    if (sd_img.empty()) sd_img = (exe_dir() / "disks" / "pistorm_rpi3aplus_sdcard.img").string();
    if (!std::filesystem::exists(widen(sd_img))) {
      a500::create_pistorm_rpi_sdcard_img(sd_img);
    }
  } else if (id == kIdModelA1200HDVampire) {
    g_cfg.a1200 = true;
    g_cfg.slow_ram = false;
    g_cfg.df0_enabled = true;
    g_cfg.kickstart = resolve_asset("roms/kick31_a1200.rom", "kick31_a1200.rom");
    g_cfg.hdf = resolve_asset("disks/a1200hd_vampire.hdf", "disks/a1200hd-40mb.hdf");
    g_cfg.a1200_accel = 1;       // Apollo Vampire 1200 V2 (Apollo Core 68080 AMMX + FPU + MMU @ 80 MHz)
    g_cfg.a1200_vampire_ram_mb = 128;
    g_cfg.rtg_card = static_cast<int>(a500::RtgCardId::ApolloVampireV4Saga);
    g_cfg.agnus_model = 11;      // Apollo SAGA Alice 2 MB
    g_cfg.denise_model = 6;      // Apollo SAGA Isabel / Lisa TrueColor
    g_cfg.paula_model = 4;       // Apollo ARNE 16-bit 8/16-Channel Audio Engine
  } else if (id == kIdModelPegasos2G3 || id == kIdModelPegasos2G4) {
    g_cfg.pegasos2 = (id == kIdModelPegasos2G4) ? 2 : 1;
    g_cfg.pegasos2_ram_mb = (id == kIdModelPegasos2G4) ? 1024 : 512;
    g_cfg.pegasos2_radeon9250 = (id == kIdModelPegasos2G4);
    g_cfg.pegasos2_rom = resolve_asset("roms/pegasos2.rom", "pegasos2.rom");
    g_cfg.pegasos2_serial_out = (exe_dir() / "pegasos2_serial_out.txt").string();
    g_cfg.bsdsocket = true;
    g_cfg.cdrom_enabled = true;
    g_cfg.df0_enabled = true;
    g_cfg.hd_floppy = true;
    g_cfg.slow_ram = false;
  } else if (id == kIdModelSam460ex || id == kIdModelSam460cr) {
    const bool is_cr = (id == kIdModelSam460cr);
    g_cfg.sam460 = is_cr ? 2 : 1;
    g_cfg.sam460_cpu_mhz = is_cr ? 1100 : 1150;
    g_cfg.sam460_gfx = is_cr ? 1 : 0;          // Sam460ex: SM502 64MB default; Sam460cr: Radeon HD 4650 512MB
    g_cfg.sam460_envy24ht = is_cr;             // Sam460cr uses Envy24HT PCIe x1 sound card
    g_cfg.sam460_sata_card = 0;                // Silicon Image SiI3512 PCI SATA
    g_cfg.sam460_uboot_rom = resolve_asset("roms/u-boot-sam460.bin", "u-boot-sam460.bin");
    g_cfg.sam460_hd_folder = (exe_dir() / "AmigaOne").string();
    g_cfg.sam460_serial_out = (exe_dir() / "amigaone500_serial_out.txt").string();
    g_cfg.bsdsocket = true;
    g_cfg.cdrom_enabled = true;
    g_cfg.df0_enabled = false;
    g_cfg.slow_ram = false;
  }
  if (!g_cfg.cd32 && !g_cfg.cdtv && (!g_cfg.hdf.empty() || !g_cfg.scsi_hd0.empty()) &&
      g_cfg.hd1.empty() && g_cfg.scsi_hd1.empty() && !g_cfg.no_work_disk) {
    g_cfg.hd1 = a500::ensure_work_hdf((exe_dir() / "disks" / "work.hdf").string());
  }
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_COMMAND: {
      if (g_mouse_captured) release_mouse();
      int id = LOWORD(wp);
      if (id == kIdExit) {
        save_roms();
        PostQuitMessage(0);
      }
      else if (id == kIdLoadRom) {
        auto p = open_file(hwnd, L"Kickstart ROM\0*.bin;*.rom\0All\0*.*\0");
        if (!p.empty()) { g_cfg.kickstart = p; save_roms(); check_ram_menu(); check_kickstart_has_workbench(hwnd, false); rebuild(); }
      } else if (id == kIdLoadExt) {
        auto p = open_file(hwnd, L"Extended ROM\0*.bin;*.rom\0All\0*.*\0");
        if (!p.empty()) { g_cfg.ext_rom = p; save_roms(); rebuild(); }
      } else if (id == kIdOpenDisksWindow) {
        open_disks_window(hwnd);
      } else if (id == kIdOpenSwSearch) {
        open_software_search(hwnd);
      } else if (id == kIdOpenBookshelf) {
        open_bookshelf_window(hwnd);
      } else if (id == kIdOpenOnlineBooksSearch) {
        open_software_search(hwnd, 0, 5);
      } else if (id == kIdOpenDocsFolder) {
        std::string dir = resolve_asset("Docs");
        if (dir.empty()) dir = (exe_dir() / "Docs").string();
        std::error_code ec;
        std::filesystem::create_directories(widen(dir), ec);
        ShellExecuteW(hwnd, L"open", widen(dir).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      } else if (id == kIdOpenManualsFolder) {
        std::string dir = resolve_asset("manuals");
        if (dir.empty()) dir = (exe_dir() / "manuals").string();
        ShellExecuteW(hwnd, L"open", widen(dir).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      } else if (id == kIdOpenModelCarousel) {
        a500::carousel::open_window(hwnd, current_model_id(), [hwnd](int cmd_id) {
          SendMessageW(hwnd, WM_COMMAND, static_cast<WPARAM>(cmd_id), 0);
        });
      } else if (id == kIdMountLha0 || id == kIdMountLha1) {
        do_browse_mount_lha(hwnd, (id == kIdMountLha0) ? 0 : 1);
      } else if (id == kIdInsert0 || id == kIdInsert1) {
        auto p = open_file(hwnd, L"ADF / LHA Virtual Drive (*.adf;*.lha;*.lzh)\0*.adf;*.lha;*.lzh\0All\0*.*\0");
        if (!p.empty()) {
          do_insert_adf((id == kIdInsert0) ? 0 : 1, p, false);
        }
      } else if (id == kIdEject0 || id == kIdEject1) {
        do_eject_adf((id == kIdEject0) ? 0 : 1);
      } else if (id == kIdLoadHdf) {
        if (g_cfg.cdtv || (g_cfg.cd32 && g_cfg.misc_proc_card != 20)) {
          MessageBoxW(hwnd,
                      g_cfg.cd32 ? L"Amiga CD32 requires the DCE SX-32 Pro expansion for a 44-pin IDE hard drive."
                                 : L"Amiga CDTV does not have a hard drive option.",
                      L"Hard Drives", MB_OK | MB_ICONINFORMATION);
        } else {
          auto p = open_hard_disk(hwnd);
          if (!p.empty() && assign_disk(hwnd, g_cfg.hdf, p)) {
            save_roms();
            check_ram_menu();
            rebuild();
          }
        }
      } else if (id == kIdLoadBoot) {
        auto p = open_file(hwnd, L"GVP / Guru ROM\0*.bin;*.rom;*.hex\0All\0*.*\0");
        if (!p.empty()) { g_cfg.boot_rom = p; save_roms(); rebuild(); }
      } else if (id == kIdReset) {
        g_exp_staging_mode = false;
        save_roms();
        rebuild();
      } else if (id == kIdRebootFromDf0) {
        if (!g_mac || !g_mac->floppy_inserted(0)) {
          MessageBoxW(hwnd,
                      L"No disk is currently inserted in DF0:.\n\n"
                      L"Insert a bootable floppy disk (.ADF / .DMS / .ZIP) in DF0: first, then choose "
                      L"'Reboot HD Model from DF0: (Keep Hard Drives Attached)'.",
                      L"Reboot from DF0:", MB_OK | MB_ICONINFORMATION);
        } else {
          g_exp_staging_mode = false;
          g_cfg.df0_enabled = true;
          g_paused = false;
          g_mac->reboot_from_df0();
          g_audio.clear();
          if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
          update_window_title();
          sync_disks_window();
        }
      } else if (id == kIdRestoreAllAndReset) {
        int mid = (g_active_model_id != 0) ? g_active_model_id : current_model_id();
        std::string fname = default_hdf_filename_for_current_model();
        std::wstring prompt = L"Restore All & Reset for the current Amiga model?\n\n"
                              L"- All expansions will be removed and the model reset to factory defaults.\n";
        if (!fname.empty()) {
          prompt += L"- Boot hard drive '" + widen(fname) +
                    L"' will be overwritten with the original backup from 'backups/'.\n";
        }
        prompt += L"- The machine will be restarted immediately.";
        if (MessageBoxW(hwnd, prompt.c_str(), L"Restore All & Reset",
                        MB_YESNO | MB_ICONWARNING) == IDYES) {
          g_exp_staging_mode = false;
          g_paused = false;
          g_mac.reset();
          std::error_code ec;
          std::filesystem::remove(widen(model_ini_path(mid)), ec);
          std::filesystem::remove(widen(default_snapshot_path()), ec);
          std::filesystem::remove(exe_dir() / "snapshots" / "default_startup.a500snap", ec);
          apply_model_factory_defaults(mid);
          std::string hd_fname = default_hdf_filename_for_current_model();
          bool hd_restored = false;
          if (!hd_fname.empty()) {
            std::string bkp = resolve_asset(("backups/" + hd_fname).c_str());
            if (!bkp.empty()) {
              std::string dst = resolve_asset(("disks/" + hd_fname).c_str());
              if (dst.empty()) {
                auto dir = std::filesystem::path(bkp).parent_path().parent_path() / "disks";
                std::error_code dec;
                std::filesystem::create_directories(dir, dec);
                dst = (dir / hd_fname).string();
              }
              std::error_code cec;
              if (std::filesystem::copy_file(bkp, dst, std::filesystem::copy_options::overwrite_existing, cec) && !cec) {
                if (!g_cfg.hdf.empty() || g_cfg.scsi_hd0.empty()) g_cfg.hdf = dst;
                else g_cfg.scsi_hd0 = dst;
                hd_restored = true;
              }
            }
          }
          g_exp_saved_cfg = g_cfg;
          save_roms();
          check_ram_menu();
          check_video_menu();
          sync_storage_menus();
          if (g_fx) sync_sliders(g_fx);
          rebuild();
          a500::expwin::refresh_window();
          InvalidateRect(hwnd, nullptr, FALSE);
          std::wstring done = L"All expansions removed and model reset to factory defaults.";
          if (hd_restored) {
            done += L"\nOriginal boot hard drive '" + widen(hd_fname) + L"' restored from backups/.";
          }
          MessageBoxW(hwnd, done.c_str(), L"Restore All & Reset", MB_OK | MB_ICONINFORMATION);
        }
      } else if (id == kIdPause) g_paused = !g_paused;
      else if (id == kIdEmuTurboFloppy || id == kIdDiskTurboFloppy) {
        g_cfg.turbo_floppy = !g_cfg.turbo_floppy;
        if (g_mac) g_mac->set_turbo_floppy(g_cfg.turbo_floppy);
        check_turbo_menu();
        save_roms();
        InvalidateRect(hwnd, nullptr, FALSE);
      } else if (id == kIdEmuTurboHd || id == kIdHdTurbo) {
        g_cfg.turbo_hd = !g_cfg.turbo_hd;
        if (g_mac) g_mac->set_turbo_hd(g_cfg.turbo_hd);
        check_turbo_menu();
        save_roms();
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      else if ((id >= kIdModelA1000Boot && id <= kIdModelCDTV) ||
               (id >= kIdModelA3000 && id <= kIdModelSam460cr)) {
        // Save the outgoing model's expansions before switching
        save_roms();
        // Apply factory defaults for the newly chosen model, then overlay any saved per-model expansion profile
        apply_model_factory_defaults(id);
        load_model_profile(id);
        save_roms();
        check_ram_menu();
        check_video_menu();
        if (g_fx) sync_sliders(g_fx);
        bool prev_stage = g_exp_staging_mode;
        g_exp_staging_mode = false;
        rebuild();
        g_exp_staging_mode = prev_stage;
        if (a500::expwin::g_exp.hwnd && IsWindow(a500::expwin::g_exp.hwnd)) {
          std::wstring wtitle = L"Expansions \u2014 " + std::wstring(machine_title(g_cfg));
          SetWindowTextW(a500::expwin::g_exp.hwnd, wtitle.c_str());
          a500::expwin::refresh_window();
        }
      } else if (id == kIdWalkerCpu33 || id == kIdWalkerCpu40) {
        if (g_cfg.walker) {
          g_cfg.walker_cpu_mhz = (id == kIdWalkerCpu40) ? 40 : 33;
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id == kIdWalkerFpu) {
        if (g_cfg.walker) {
          g_cfg.walker_fpu = !g_cfg.walker_fpu;
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id >= kIdWalkerRam0 && id <= kIdWalkerRam96) {
        if (g_cfg.walker) {
          static const int kWalkerRamMbs[7] = {0, 4, 8, 16, 32, 64, 96};
          g_cfg.walker_ram_mb = kWalkerRamMbs[id - kIdWalkerRam0];
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id == kIdWalkerManual) {
        open_manual_in_host_viewer(hwnd, "manuals/Amiga_Walker_Prototype_Technical_Manual.txt");
      } else if (id == kIdWalkerMountWb0) {
        do_insert_adf(0, resolve_asset("disks/wb32_walker_install.adf", "disks/wb32_walker_workbench.adf"), true);
      } else if (id == kIdSlow) { g_cfg.slow_ram = !g_cfg.slow_ram; save_roms(); check_ram_menu(); rebuild(); }
      else if (id >= kIdRam0 && id <= kIdRam8) {
        int mb = (id == kIdRam0) ? 0 : (id - kIdRam0) * 2;
        if (id == kIdRam2) mb = 2;
        if (id == kIdRam4) mb = 4;
        if (id == kIdRam8) mb = 8;
        g_cfg.gvp_ram_mb = mb;
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id == kIdVidRgb || id == kIdVidComp || id == kIdVidRf) {
        g_video.path = id == kIdVidRf ? a500::VideoPath::Rf
                       : id == kIdVidComp ? a500::VideoPath::Composite
                                          : a500::VideoPath::Rgb;
        check_video_menu();
        save_video();
        InvalidateRect(hwnd, nullptr, FALSE);
      } else if (id == kIdVidInputToggle || id == kIdVidInputAuto ||
                 id == kIdVidInputAmiga || id == kIdVidInputRtg ||
                 id == kIdVidInputRpi || id == kIdVidInputPcBridge) {
        if (id == kIdVidInputToggle) {
          if (g_mac) {
            g_mac->toggle_display_input();
            g_cfg.display_input_mode = g_mac->display_input_mode();
          } else {
            g_cfg.display_input_mode = (g_cfg.display_input_mode == 1) ? 2 : 1;
          }
        } else if (id == kIdVidInputAuto) {
          g_cfg.display_input_mode = 0;
          if (g_mac) g_mac->set_display_input_mode(0);
        } else if (id == kIdVidInputAmiga) {
          g_cfg.display_input_mode = 1;
          if (g_mac) g_mac->set_display_input_mode(1);
        } else if (id == kIdVidInputRtg) {
          g_cfg.display_input_mode = 2;
          if (g_mac) g_mac->set_display_input_mode(2);
        } else if (id == kIdVidInputRpi) {
          if (g_mac && g_mac->pistorm_active()) {
            g_cfg.display_input_mode = 3;
            g_mac->set_display_input_mode(3);
          }
        } else if (id == kIdVidInputPcBridge) {
          if (g_mac && g_mac->pc_bridge_active()) {
            g_cfg.display_input_mode = 4;
            g_mac->set_display_input_mode(4);
          }
        }
        if (g_mac && (g_mac->showing_rpi_direct() || g_mac->showing_pc_bridge()) && g_mouse_captured) {
          release_mouse();
        }
        check_video_menu();
        save_roms();
        update_window_title();
        trigger_video_input_osd();
        InvalidateRect(hwnd, nullptr, FALSE);
      } else if (id == kIdRpiAttachSd) {
        rpi_attach_sd_dialog(hwnd);
      } else if (id == kIdRpiEjectSd) {
        if (g_mac && g_mac->pistorm_active()) {
          g_cfg.pistorm_sd_path.clear();
          g_mac->rpi_direct().eject_sd();
          save_roms();
          InvalidateRect(hwnd, nullptr, FALSE);
        }
      } else if (id == kIdRpiReboot) {
        if (g_mac && g_mac->pistorm_active()) {
          g_mac->rpi_direct().reboot();
          InvalidateRect(hwnd, nullptr, FALSE);
        }
      } else if (id == kIdVidPal || id == kIdVidNtsc) {
        g_cfg.ntsc = (id == kIdVidNtsc);
        if (g_mac) g_mac->set_ntsc(g_cfg.ntsc);
        if (hwnd) SetTimer(hwnd, 1, g_cfg.ntsc ? 16 : 20, nullptr);
        check_video_menu();
        save_roms();
        update_window_title();
        InvalidateRect(hwnd, nullptr, FALSE);
      } else if (id == kIdBezel1084) {
        g_video.bezel = !g_video.bezel;
        check_video_menu();
        if (g_fx) sync_sliders(g_fx);
        save_video();
        InvalidateRect(hwnd, nullptr, FALSE);
      } else if (id == kIdVidEffects) {
        open_effects(hwnd);
      } else if (id >= kIdDrv1 && id <= kIdDrv4) {
        g_cfg.drives = 1 + (id - kIdDrv1);
        CheckMenuRadioItem(g_menu, kIdDrv1, kIdDrv4, id, MF_BYCOMMAND);
        rebuild();
      } else if (id >= kIdDfInsert && id < kIdDfInsert + 4) {
        int unit = id - kIdDfInsert;
        std::string p = open_file(hwnd, L"Amiga Disk / Archive (*.adf;*.dms;*.zip;*.lha;*.lhz;*.lzh)\0*.adf;*.dms;*.zip;*.lha;*.lhz;*.lzh\0All files\0*.*\0");
        if (!p.empty()) {
          if (unit < 2) {
            do_insert_adf(unit, p, false);
          } else {
            if (unit == 2) g_cfg.df2 = p;
            else g_cfg.df3 = p;
            if (g_cfg.drives < unit + 1) {
              g_cfg.drives = unit + 1;
              CheckMenuRadioItem(g_menu, kIdDrv1, kIdDrv4, kIdDrv1 + g_cfg.drives - 1, MF_BYCOMMAND);
              rebuild();
            } else if (g_mac) {
              g_mac->insert_floppy(unit, p);
            }
            save_roms();
            InvalidateRect(hwnd, nullptr, FALSE);
          }
        }
      } else if (id >= kIdDfEject && id < kIdDfEject + 4) {
        int unit = id - kIdDfEject;
        if (unit < 2) {
          do_eject_adf(unit);
        } else {
          if (unit == 2) g_cfg.df2.clear();
          else g_cfg.df3.clear();
          if (g_mac) g_mac->eject_floppy(unit);
          save_roms();
          InvalidateRect(hwnd, nullptr, FALSE);
        }
      } else if (id >= kIdHdAttach && id < kIdHdAttach + 2) {
        int slot = id - kIdHdAttach;
        if (g_cfg.cdtv || g_cfg.cd32) {
          MessageBoxW(hwnd,
                      g_cfg.cd32 ? L"Amiga CD32 does not have a hard drive option."
                                 : L"Amiga CDTV does not have a hard drive option.",
                      L"Hard Drives", MB_OK | MB_ICONINFORMATION);
        } else if (slot == 1 && !g_cfg.a600 && !g_cfg.a1200 && g_cfg.a4000 == 0 && g_cfg.a3000 == 0 && g_cfg.a2500 == 0) {
          MessageBoxW(hwnd,
                      L"Only Amiga 600HD, Amiga 1200HD, Amiga 2500, and Amiga 3000 support a second hard drive.\n"
                      L"GVP HD8+ and GVP A530 support 1 hard drive only (HD0 at SCSI ID 0; no CD-ROM).",
                      L"Hard Drives", MB_OK | MB_ICONINFORMATION);
        } else {
          std::string p = open_hard_disk(hwnd);
          const bool had_hd = !g_cfg.hdf.empty() || !g_cfg.hd1.empty();
          if (!p.empty() && slot == 1 && g_cfg.hdf.empty() && g_cfg.a4000 != 0) {
            if (MessageBoxW(hwnd, L"The Amiga sees IDE HD1 only when there is an IDE HD0.\n\nAttach this disk as HD0?",
                            L"Hard disks", MB_YESNO | MB_ICONQUESTION) == IDYES) {
              slot = 0;
            }
          }
          if (!p.empty() && assign_disk(hwnd, slot == 0 ? g_cfg.hdf : g_cfg.hd1, p)) {
            if ((g_cfg.a600 || g_cfg.a1200) && !had_hd) g_cfg.cdrom_enabled = true;
            save_roms();
            check_ram_menu();
            rebuild();
          }
        }
      } else if (id >= kIdHdDetach && id < kIdHdDetach + 2) {
        int slot = id - kIdHdDetach;
        if (slot == 0) g_cfg.hdf.clear();
        else g_cfg.hd1.clear();
        if (slot == 1) g_cfg.no_work_disk = true;
        if (g_cfg.hdf.empty() && g_cfg.hd1.empty()) {
          g_cfg.cdrom_enabled = false;
          g_cfg.cdrom.clear();
        }
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdHdRo && id < kIdHdRo + 2) {
        int slot = id - kIdHdRo;
        bool* flag = (slot == 0) ? &g_cfg.hd0_ro : &g_cfg.hd1_ro;
        *flag = !*flag;
        save_roms();
        sync_storage_menus();
        rebuild();
      } else if (id == kIdHdInfo) {
        std::wstring msg;
        const int max_units = g_mac ? g_mac->max_hd_units()
                                    : (g_cfg.cdtv ? 0 : ((g_cfg.a600 || g_cfg.a1200) ? 2 : (g_cfg.side == 0 || g_cfg.side == 1 ? 1 : 0)));
        wchar_t hdr[160];
        wsprintfW(hdr, L"Supported hard drives on this model: %d\n\n", max_units);
        msg += hdr;
        const char* paths[2] = {g_cfg.hdf.c_str(), g_cfg.hd1.c_str()};
        const wchar_t* bus = (g_cfg.a600 || g_cfg.a1200) ? L"IDE unit" : L"SCSI id";
        for (int i = 0; i < max_units && i < 2; ++i) {
          wchar_t line[160];
          if (!g_mac || !g_mac->hd_present(i)) wsprintfW(line, L"HD%d  %s %d  not attached\n", i, bus, i);
          else wsprintfW(line, L"HD%d  %s %d  %u MB\n", i, bus, i, static_cast<unsigned>(g_mac->hd_bytes(i) >> 20));
          msg += line;
          if (paths[i][0]) msg += widen(paths[i]) + L"\n";
        }
        if (!g_cfg.a600 && !g_cfg.a1200 && (g_cfg.side == 0 || g_cfg.side == 1)) {
          msg += L"\nNote: GVP HD8+ and GVP A530 support 1 hard drive only (HD0 at SCSI ID 0; no CD-ROM).";
        } else if (cdrom_model_ok()) {
          msg += L"\nCD-ROM: Attached (SCSI ID 2 / omniscsi.device Unit 2).";
        }
        MessageBoxW(hwnd, msg.c_str(), L"Hard drives", MB_OK);
      } else if (id == kIdHdRestoreDefault) {
        std::string fname = default_hdf_filename_for_current_model();
        if (fname.empty()) {
          MessageBoxW(hwnd,
                      L"The currently selected model does not have a default boot hard drive.",
                      L"Restore Default Hard Drive", MB_OK | MB_ICONINFORMATION);
          return 0;
        }
        std::string bkp = resolve_asset(("backups/" + fname).c_str());
        if (bkp.empty()) {
          MessageBoxW(hwnd,
                      (L"Backup image not found in backups/" + widen(fname)).c_str(),
                      L"Restore Default Hard Drive", MB_OK | MB_ICONWARNING);
          return 0;
        }
        std::wstring prompt = L"Restore default hard drive image '" + widen(fname) +
                              L"' from 'backups/' to the current model?\n\n"
                              L"This will overwrite any changes made on the current hard drive and reboot the machine.";
        if (MessageBoxW(hwnd, prompt.c_str(), L"Restore Default Hard Drive",
                        MB_YESNO | MB_ICONQUESTION) == IDYES) {
          std::string dst = resolve_asset(("disks/" + fname).c_str());
          if (dst.empty()) {
            auto dir = std::filesystem::path(bkp).parent_path().parent_path() / "disks";
            std::error_code dec;
            std::filesystem::create_directories(dir, dec);
            dst = (dir / fname).string();
          }
          g_mac.reset();
          std::error_code ec;
          bool ok = std::filesystem::copy_file(bkp, dst, std::filesystem::copy_options::overwrite_existing, ec);
          if (!ec && ok) {
            g_cfg.hdf = dst;
            save_roms();
            check_ram_menu();
            rebuild();
            MessageBoxW(hwnd,
                        (L"Restored default hard drive '" + widen(fname) + L"' from backups/ and rebooted.").c_str(),
                        L"Restore Default Hard Drive", MB_OK | MB_ICONINFORMATION);
          } else {
            rebuild();
            MessageBoxW(hwnd,
                        (L"Failed to restore '" + widen(fname) + L"' from backups/.").c_str(),
                        L"Restore Default Hard Drive", MB_OK | MB_ICONERROR);
          }
        }
      } else if (id == kIdCdEnabled) {
        if (!cdrom_model_ok()) {
          MessageBoxW(hwnd,
                      L"CD-ROM is supported on Amiga CDTV, A500 + A570, Amiga 600HD, Amiga 1200HD, Amiga 2500, Amiga 3000, and Amiga 4000.",
                      L"CD-ROM", MB_OK | MB_ICONINFORMATION);
          return 0;
        }
        g_cfg.cdrom_enabled = !g_cfg.cdrom_enabled;
        if (g_mac) {
          if (g_cfg.cdrom_enabled && !g_mac->gvp_cdrom_ready()) {
            rebuild();
          } else {
            g_mac->set_cdrom_enabled(g_cfg.cdrom_enabled);
          }
        }
        save_roms();
        check_ram_menu();
        InvalidateRect(hwnd, nullptr, FALSE);
      } else if (id == kIdCdInsert) {
        std::string p = open_file(hwnd, L"CD-ROM image (*.iso;*.cue;*.bin;*.img)\0*.iso;*.cue;*.bin;*.img\0All files\0*.*\0", (exe_dir() / "media").wstring());
        if (!p.empty()) do_insert_cdrom_path(hwnd, p);
      } else if (id == kIdCdEject) {
        g_cfg.cdrom.clear();
        if (g_mac) g_mac->eject_cdrom();
        save_roms();
        sync_storage_menus();
        InvalidateRect(hwnd, nullptr, FALSE);
      } else if (id == kIdCdInfo) {
        std::wstring msg;
        if (!cdrom_model_ok()) {
          msg = L"CD-ROM: Unavailable on this configuration.\n"
                L"Supported on Amiga CDTV, A500 + A570, Amiga 600HD, Amiga 1200HD, Amiga 2500, Amiga 3000, and Amiga 4000.";
        } else {
          msg += g_cfg.cdrom_enabled ? L"CD-ROM drive: Enabled\n" : L"CD-ROM drive: Disabled\n";
          if (g_cfg.cd32) {
            msg += L"Controller: Ready (CD32 Akiko DMA + cd.device)\n";
          } else if (g_cfg.cdtv || g_cfg.side == 3) {
            msg += L"Controller: Ready (CDTV / A570 DMAC + CR-511-B / cdtv.device)\n";
          } else {
            msg += (g_mac && g_mac->gvp_cdrom_ready())
                       ? L"Controller: Ready (SCSI ID 2 / omniscsi.device Unit 2)\n"
                       : L"Controller: Not ready\n";
          }
          if (g_mac && g_mac->cdrom_inserted()) {
            msg += L"Medium: Inserted  (" + widen(g_mac->cdrom_volume_id()) + L")\n";
          } else {
            msg += L"Medium: Empty (No disc inserted)\n";
          }
          if (!g_cfg.cdrom.empty()) msg += L"Image: " + widen(g_cfg.cdrom) + L"\n";
        }
        MessageBoxW(hwnd, msg.c_str(), L"CD-ROM", MB_OK);
      } else if (id == kIdPc286) {
        g_cfg.pc286 = !g_cfg.pc286;
        CheckMenuItem(g_menu, kIdPc286, MF_BYCOMMAND | (g_cfg.pc286 ? MF_CHECKED : MF_UNCHECKED));
        if (g_mac) g_mac->set_pc286(g_cfg.pc286);
      } else if (id == kIdCdtvFmv) {
        if (g_cfg.cdtv) {
          g_cfg.cdtv_fmv = !g_cfg.cdtv_fmv;
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id == kIdCdtvExtFloppy) {
        if (g_cfg.cdtv) {
          g_cfg.df0_enabled = !g_cfg.df0_enabled;
          if (!g_cfg.df0_enabled) g_cfg.df0.clear();
          save_roms();
          check_ram_menu();
          if (g_mac) {
            g_mac->set_floppy_enabled(0, g_cfg.df0_enabled);
            sync_disks_window();
          }
        }
      } else if (id == kIdCd32ExtFloppy) {
        if (g_cfg.cd32) {
          g_cfg.df0_enabled = !g_cfg.df0_enabled;
          g_cfg.cd32_ext_floppy = g_cfg.df0_enabled;
          if (!g_cfg.df0_enabled) g_cfg.df0.clear();
          save_roms();
          check_ram_menu();
          if (g_mac) {
            g_mac->set_floppy_enabled(0, g_cfg.df0_enabled);
            sync_disks_window();
          }
          InvalidateRect(hwnd, nullptr, FALSE);
        }
      } else if (id >= kIdA601None && id <= kIdA601_1024) {
        if (g_cfg.a600) {
          g_cfg.a601_kb = (id == kIdA601_512) ? 512 : (id == kIdA601_1024 ? 1024 : 0);
          g_cfg.slow_ram = (g_cfg.a601_kb != 0);
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id == kIdA1000_A1050) {
        if (g_cfg.a1000) {
          g_cfg.a1000_a1050 = !g_cfg.a1000_a1050;
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id >= kIdA1000FastNone && id <= kIdA1000FastGarg80) {
        if (g_cfg.a1000) {
          if (id == kIdA1000FastNone) {
            g_cfg.a1000_fast_card = 0;
          } else if (id == kIdA1000FastMicron) {
            g_cfg.a1000_fast_card = 1;
            g_cfg.a1000_fast_kb = 2048;
          } else {
            g_cfg.a1000_fast_card = 2;
            const int kbs[5] = {1024, 1536, 2048, 4096, 8192};
            g_cfg.a1000_fast_kb = kbs[id - kIdA1000FastGarg10];
          }
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id >= kIdA500TrapNone && id <= kIdA500TrapMTec2M) {
        g_cfg.a500_trapdoor = id - kIdA500TrapNone;
        g_cfg.slow_ram = (g_cfg.a500_trapdoor != 0);
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdA500FastNone && id <= kIdA500FastExp8) {
        if (id == kIdA500FastNone) {
          g_cfg.a500_fast_card = 0;
        } else if (id == kIdA500FastMicron) {
          g_cfg.a500_fast_card = 1;
        } else {
          g_cfg.a500_fast_card = 2;
          const int mbs[3] = {2, 4, 8};
          g_cfg.exp8000_ram_mb = mbs[id - kIdA500FastExp2];
        }
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id == kIdExp8000Cpu00 || id == kIdExp8000Cpu10) {
        g_cfg.exp8000_68010 = (id == kIdExp8000Cpu10);
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdExp8000FpuNone && id <= kIdExp8000Fpu25) {
        const int fpus[4] = {0, 12, 16, 25};
        g_cfg.exp8000_fpu_mhz = fpus[id - kIdExp8000FpuNone];
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id == kIdA500A562Rtc) {
        g_cfg.a500_a562_rtc = !g_cfg.a500_a562_rtc;
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdZ2RamNone && id <= kIdZ2RamA2058_8) {
        if (id == kIdZ2RamNone) {
          g_cfg.zorro2_ram_card = 0;
        } else if (id == kIdZ2RamA2052) {
          g_cfg.zorro2_ram_card = 1;
          g_cfg.zorro2_ram_mb = 2;
        } else {
          g_cfg.zorro2_ram_card = 2;
          const int mbs[3] = {2, 4, 8};
          g_cfg.zorro2_ram_mb = mbs[id - kIdZ2RamA2058_2];
        }
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id == kIdA2232Enable) {
        g_cfg.a2232 = !g_cfg.a2232;
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id == kIdA2232OutFile) {
        std::string p = open_file(hwnd, L"Serial Output Log (*.txt;*.bin)\0*.txt;*.bin\0All\0*.*\0");
        if (!p.empty()) {
          g_cfg.a2232_out_file = p;
          if (g_mac) g_mac->a2232().set_output_file(p);
        }
      } else if (id == kIdA2232InFile) {
        std::string p = open_file(hwnd, L"Serial Input File (*.*)\0*.*\0");
        if (!p.empty()) {
          g_cfg.a2232_in_file = p;
          if (g_mac) g_mac->a2232().set_input_file(p);
        }
      } else if (id == kIdA2232Disk) {
        do_insert_adf(0, resolve_asset("drivers/commodore_a2232_install.adf"), true);
      }
      if ((id >= kIdA3kAccNone && id <= kIdA3kAccCsPpc) ||
          (id >= kIdA3kAccExtraBase && id <= kIdA3kAccExtraLast)) {
        if (g_cfg.a3000 != 0) {
          g_cfg.a3000_accel = (id >= kIdA3kAccExtraBase) ? (10 + (id - kIdA3kAccExtraBase)) : (id - kIdA3kAccNone);
          if (g_cfg.a3000_accel == 1) {
            if (g_cfg.a3000_accel_mhz != 28 && g_cfg.a3000_accel_mhz != 33) g_cfg.a3000_accel_mhz = 28;
            if (g_cfg.a3000_accel_ram_mb > 64) g_cfg.a3000_accel_ram_mb = 4;
          } else if (g_cfg.a3000_accel == 2) {
            if (g_cfg.a3000_accel_mhz != 28 && g_cfg.a3000_accel_mhz != 33 && g_cfg.a3000_accel_mhz != 40)
              g_cfg.a3000_accel_mhz = 40;
            if (g_cfg.a3000_accel_ram_mb < 4) g_cfg.a3000_accel_ram_mb = 8;
          } else if (g_cfg.a3000_accel == 3) {
            if (g_cfg.a3000_accel_mhz != 50 && g_cfg.a3000_accel_mhz != 60) g_cfg.a3000_accel_mhz = 50;
            if (g_cfg.a3000_accel_ram_mb < 4) g_cfg.a3000_accel_ram_mb = 16;
          } else if (g_cfg.a3000_accel == 4) {
            g_cfg.a3000_accel_mhz = 25;
            g_cfg.a3000_accel_ram_mb = 0;
          } else if (g_cfg.a3000_accel == 5) {
            g_cfg.a3000_accel_mhz = 80;
            if (g_cfg.a3000_accel_ram_mb < 16) g_cfg.a3000_accel_ram_mb = 32;
            if (g_cfg.rtg_card == 0) g_cfg.rtg_card = static_cast<int>(a500::RtgCardId::ApolloVampireV4Saga);
            g_cfg.display_input_mode = 0;
          } else if (g_cfg.a3000_accel == 6) {  // Blizzard 4030
            g_cfg.a3000_accel_mhz = 50;
            g_cfg.a3000_accel_ram_mb = 0;
          } else if (g_cfg.a3000_accel == 7) {  // CyberStorm Mk II
            g_cfg.a3000_accel_mhz = 50;
            if (g_cfg.a3000_accel_ram_mb < 16) g_cfg.a3000_accel_ram_mb = 32;
          } else if (g_cfg.a3000_accel == 8 || g_cfg.a3000_accel == 9) {  // CyberStorm Mk III / PPC
            g_cfg.a3000_accel_mhz = 50;
            if (g_cfg.a3000_accel_ram_mb < 32) g_cfg.a3000_accel_ram_mb = 64;
          } else if (g_cfg.a3000_accel == 10) {  // Hardital PowerChanger 040
            g_cfg.a3000_accel_mhz = 33;
            g_cfg.a3000_accel_ram_mb = 0;
          } else if (g_cfg.a3000_accel == 11) {  // MacroSystem Warp Engine 3028/3033/3040
            g_cfg.a3000_accel_mhz = 40;
            if (g_cfg.a3000_accel_ram_mb < 16) g_cfg.a3000_accel_ram_mb = 32;
          } else if (g_cfg.a3000_accel == 12) {  // PP&S Mercury 040
            g_cfg.a3000_accel_mhz = 33;
            if (g_cfg.a3000_accel_ram_mb == 0 || g_cfg.a3000_accel_ram_mb > 32) g_cfg.a3000_accel_ram_mb = 16;
          } else if (g_cfg.a3000_accel == 13) {  // PP&S A3000/040
            g_cfg.a3000_accel_mhz = 25;
            g_cfg.a3000_accel_ram_mb = 0;
          }
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id >= kIdA3kAccDrv0 && id <= kIdA3kAccPdf) {
        static const char* kA3kDrvFiles[14] = {
            "",
            "drivers/gvp_4040_install.adf",
            "drivers/apollo_3040_3060_install.adf",
            "drivers/apollo_3040_3060_install.adf",
            "drivers/commodore_a3640_install.adf",
            "drivers/rtg_vampire_v4_saga_install.adf",
            "drivers/blizzard_4030_install.adf",
            "drivers/cyberstorm_mk2_install.adf",
            "drivers/cyberstorm_mk3_install.adf",
            "drivers/cyberstorm_ppc_install.adf",
            "drivers/hardital_powerchanger_install.adf",
            "drivers/macrosystem_warpengine_install.adf",
            "drivers/pps_mercury_install.adf",
            "drivers/pps_3000_040_install.adf",
        };
        static const char* kA3kPkgFiles[14] = {
            "",
            "drivers/GForce3040.dms",
            "drivers/ApolloInstall-50.dms",
            "drivers/ApolloInstall-50.dms",
            "",
            "drivers/SAGADriver.lha",
            "",
            "drivers/P5-SCSI-Tools-20.lha",
            "drivers/P5-SCSI-Tools-20.lha",
            "drivers/P5-SCSI-Tools-20.lha",
            "",
            "drivers/WarpEngine.dms",
            "drivers/PPS_Mercury.dms",
            "",
        };
        static const char* kA3kManFiles[14] = {
            "",
            "manuals/gvp_gforce_4040_manual.txt",
            "manuals/apollo_3040_3060_manual.txt",
            "manuals/apollo_3040_3060_manual.txt",
            "manuals/commodore_a3640_manual.txt",
            "manuals/rtg_vampire_v4_saga_manual.txt",
            "manuals/phase5_blizzard_4030_manual.txt",
            "manuals/phase5_cyberstorm_mk2_manual.txt",
            "manuals/phase5_cyberstorm_mk3_manual.txt",
            "manuals/phase5_cyberstorm_ppc_manual.txt",
            "manuals/hardital_powerchanger_manual.txt",
            "manuals/macrosystem_warpengine_manual.txt",
            "manuals/pps_mercury_manual.txt",
            "manuals/pps_3000_040_manual.txt",
        };
        static const char* kA3kPdfFiles[14] = {
            "",
            "manuals/GForce3040.pdf",
            "manuals/Apollo4060.pdf",
            "manuals/Apollo4060.pdf",
            "",
            "",
            "manuals/Blizzard4030.pdf",
            "manuals/CyberStorm2.pdf",
            "manuals/CyberStorm3.pdf",
            "manuals/CSPPC.pdf",
            "manuals/PowerChanger040.pdf",
            "manuals/WarpEngine.pdf",
            "manuals/Mercury040.pdf",
            "manuals/Progressive3000.pdf",
        };
        int acc = std::clamp(g_cfg.a3000_accel, 0, 13);
        if (acc > 0) {
          if (id == kIdA3kAccDrv0 || id == kIdA3kAccDrv1) {
            do_insert_adf(id == kIdA3kAccDrv1 ? 1 : 0, resolve_asset(kA3kDrvFiles[acc]), true);
          } else if (id == kIdA3kAccPkg && kA3kPkgFiles[acc][0] != '\0') {
            do_insert_adf(1, resolve_asset(kA3kPkgFiles[acc]), true);
          } else if (id == kIdA3kAccMan && kA3kManFiles[acc][0] != '\0') {
            open_manual_in_host_viewer(hwnd, kA3kManFiles[acc]);
          } else if (id == kIdA3kAccPdf && kA3kPdfFiles[acc][0] != '\0') {
            open_manual_in_host_viewer(hwnd, kA3kPdfFiles[acc]);
          }
        }
      } else if (id >= kIdA3kAccMhz25 && id <= kIdA3kAccMhz66) {
        if (g_cfg.a3000 != 0) {
          const int mhzs[7] = {25, 28, 33, 40, 50, 60, 66};
          g_cfg.a3000_accel_mhz = mhzs[id - kIdA3kAccMhz25];
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id >= kIdA3kAccRam0 && id <= kIdA3kAccRam128) {
        if (g_cfg.a3000 != 0) {
          const int mbs[9] = {0, 1, 2, 4, 8, 16, 32, 64, 128};
          g_cfg.a3000_accel_ram_mb = mbs[id - kIdA3kAccRam0];
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id == kIdA3kDiskGForce || id == kIdDrvGvp4040) {
        do_insert_adf(0, resolve_asset("drivers/gvp_4040_install.adf", "drivers/gvp_gforce040_install.adf"), true);
      } else if (id == kIdA3kDiskApollo) {
        do_insert_adf(0, resolve_asset("drivers/apollo_3040_3060_install.adf"), true);
      } else if (id == kIdA3kDiskA3640) {
        do_insert_adf(0, resolve_asset("drivers/commodore_a3640_install.adf"), true);
      } else if (id == kIdDrvGvp4060) {
        do_insert_adf(0, resolve_asset("drivers/gvp_4060_install.adf"), true);
      } else if (id == kIdDrvBlizz4030) {
        do_insert_adf(0, resolve_asset("drivers/blizzard_4030_install.adf"), true);
      } else if (id == kIdDrvCsMk1) {
        do_insert_adf(0, resolve_asset("drivers/cyberstorm_mk1_install.adf"), true);
      } else if (id == kIdDrvCsMk2) {
        do_insert_adf(0, resolve_asset("drivers/cyberstorm_mk2_install.adf"), true);
      } else if (id == kIdDrvCsMk3) {
        do_insert_adf(0, resolve_asset("drivers/cyberstorm_mk3_install.adf"), true);
      } else if (id == kIdDrvCsPpc) {
        do_insert_adf(0, resolve_asset("drivers/cyberstorm_ppc_install.adf"), true);
      } else if (id == kIdDrvCvPpc) {
        do_insert_adf(0, resolve_asset("drivers/cybervision_ppc_install.adf"), true);
      } else if (id == kIdDrvPowerUpUtils) {
        do_insert_adf(0, resolve_asset("drivers/powerup_utilities_support.adf"), true);
      } else if (id == kIdOpenPowerUpSite) {
        ShellExecuteW(hwnd, L"open", L"https://powerup.amigaworld.de/index.php?lang=en&page=13", nullptr, nullptr, SW_SHOWNORMAL);
      } else if (id >= kIdManGvp4040 && id <= kIdManPowerUpGuide) {
        static const char* kManualFiles[9] = {
            "manuals/gvp_gforce_4040_manual.txt",
            "manuals/gvp_4060_trex2_manual.txt",
            "manuals/phase5_blizzard_4030_manual.txt",
            "manuals/phase5_cyberstorm_mk1_manual.txt",
            "manuals/phase5_cyberstorm_mk2_manual.txt",
            "manuals/phase5_cyberstorm_mk3_manual.txt",
            "manuals/phase5_cyberstorm_ppc_manual.txt",
            "manuals/phase5_cybervision_ppc_manual.txt",
            "manuals/powerup_ppc_software_guide.txt",
        };
        int idx = id - kIdManGvp4040;
        open_manual_in_host_viewer(hwnd, kManualFiles[idx]);
      } else if (id >= kIdA600AccelNone && id <= kIdA600AccelViper080) {
        if (g_cfg.a600) {
          g_cfg.a600_accel = id - kIdA600AccelNone;
          if (g_cfg.a600_accel == 3) {
            if (g_cfg.rtg_card == 0) g_cfg.rtg_card = static_cast<int>(a500::RtgCardId::ApolloVampireV4Saga);
            g_cfg.display_input_mode = 0;
          } else if (g_cfg.rtg_card == static_cast<int>(a500::RtgCardId::ApolloVampireV4Saga)) {
            g_cfg.rtg_card = 0;
          }
          check_ram_menu();
          rebuild();
          if (g_cfg.a600_accel == 3) trigger_video_input_osd();
        }
      } else if (id >= kIdA620Ram && id <= kIdA620Ram + 3) {
        if (g_cfg.a600) {
          const int mb[4] = {1, 2, 4, 8};
          g_cfg.a620_ram_mb = mb[id - kIdA620Ram];
          check_ram_menu();
          if (g_cfg.a600_accel == 1) rebuild();
        }
      } else if (id == kIdA630Clk33 || id == kIdA630Clk50) {
        if (g_cfg.a600) {
          g_cfg.a630_mhz = (id == kIdA630Clk33) ? 33 : 50;
          check_ram_menu();
          if (g_cfg.a600_accel == 2) rebuild();
        }
      } else if (id >= kIdA630Ram && id <= kIdA630Ram + 3) {
        if (g_cfg.a600) {
          const int mb[4] = {4, 8, 16, 32};
          g_cfg.a630_ram_mb = mb[id - kIdA630Ram];
          check_ram_menu();
          if (g_cfg.a600_accel == 2) rebuild();
        }
      } else if (id == kIdA1200AccelNone || id == kIdA1200AccelVampire080 || id == kIdA1200AccelBlizzPpc) {
        if (g_cfg.a1200) {
          g_cfg.a1200_accel = (id == kIdA1200AccelBlizzPpc) ? 2 : (id == kIdA1200AccelVampire080 ? 1 : 0);
          if (g_cfg.a1200_accel == 1) {
            if (g_cfg.rtg_card == 0) g_cfg.rtg_card = static_cast<int>(a500::RtgCardId::ApolloVampireV4Saga);
            g_cfg.display_input_mode = 0;
          } else if (g_cfg.rtg_card == static_cast<int>(a500::RtgCardId::ApolloVampireV4Saga)) {
            g_cfg.rtg_card = 0;
          }
          save_roms();
          check_ram_menu();
          rebuild();
          if (g_cfg.a1200_accel == 1) trigger_video_input_osd();
        }
      } else if ((id >= kIdA1200VampRam16 && id <= kIdA1200VampRam128) ||
                 (id >= kIdA1200VampRam4 && id <= kIdA1200VampRam256)) {
        if (g_cfg.a1200) {
          if (id == kIdA1200VampRam4) g_cfg.a1200_vampire_ram_mb = 4;
          else if (id == kIdA1200VampRam8) g_cfg.a1200_vampire_ram_mb = 8;
          else if (id == kIdA1200VampRam256) g_cfg.a1200_vampire_ram_mb = 256;
          else {
            const int mb[4] = {16, 32, 64, 128};
            g_cfg.a1200_vampire_ram_mb = mb[id - kIdA1200VampRam16];
          }
          save_roms();
          check_ram_menu();
          if (g_cfg.a1200_accel >= 1) rebuild();
        }
      } else if (id >= kIdBlizzPpc68kLC040 && id <= kIdBlizzPpc68k060) {
        g_cfg.blizzppc_68k_type = id - kIdBlizzPpc68kLC040;
        save_roms();
        check_ram_menu();
        if (g_cfg.a1200 && g_cfg.a1200_accel == 2) rebuild();
      } else if (id >= kIdBlizzPpc603e160 && id <= kIdBlizzPpc603e250) {
        const int pmhz[4] = {160, 200, 240, 250};
        g_cfg.blizzppc_ppc_mhz = pmhz[id - kIdBlizzPpc603e160];
        save_roms();
        check_ram_menu();
        if (g_cfg.a1200 && g_cfg.a1200_accel == 2) rebuild();
      } else if (id >= kIdBlizzPpc68kMhz25 && id <= kIdBlizzPpc68kMhz66) {
        const int mhzs[6] = {25, 33, 40, 50, 60, 66};
        g_cfg.blizzppc_68k_mhz = mhzs[id - kIdBlizzPpc68kMhz25];
        save_roms();
        check_ram_menu();
        if (g_cfg.a1200 && g_cfg.a1200_accel == 2) rebuild();
      } else if (id == kIdDrvBlizzPpc) {
        do_insert_adf(0, resolve_asset("drivers/blizzard_ppc_install.adf"), true);
      } else if (id == kIdManBlizzPpc) {
        open_manual_in_host_viewer(hwnd, "manuals/phase5_blizzard_ppc_manual.txt");
      } else if (id >= kIdCbmScsiNone && id <= kIdCbmScsiA4091) {
        g_cfg.commodore_scsi_ctrl = id - kIdCbmScsiNone;
        g_cfg.a2090 = (g_cfg.commodore_scsi_ctrl != 0);
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdA2091Ram0 && id <= kIdA2091Ram2048) {
        const int kbs[4] = {0, 512, 1024, 2048};
        g_cfg.a2091_ram_kb = kbs[id - kIdA2091Ram0];
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id == kIdCdtvScsiEnable) {
        g_cfg.cdtv_scsi = !g_cfg.cdtv_scsi;
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id == kIdA570ScsiEnable) {
        g_cfg.a570_scsi = !g_cfg.a570_scsi;
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id == kIdA2031Video) {
        g_cfg.a2031_video = !g_cfg.a2031_video;
        save_roms();
        check_ram_menu();
        check_video_menu();
        if (g_fx) sync_sliders(g_fx);
        save_video();
        InvalidateRect(hwnd, nullptr, FALSE);
      } else if (id == kIdA520Modulator) {
        g_cfg.a520_modulator = !g_cfg.a520_modulator;
        save_roms();
        check_ram_menu();
        check_video_menu();
        if (g_fx) sync_sliders(g_fx);
        save_video();
        InvalidateRect(hwnd, nullptr, FALSE);
      } else if (id == kIdCd32Fmv) {
        g_cfg.cd32_fmv = !g_cfg.cd32_fmv;
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdDrvCbmA2090 && id <= kIdDrvCbmCd32Fmv) {
        static const char* kCbmDrvFiles[8] = {
            "drivers/commodore_a2090_install.adf",
            "drivers/commodore_a2090a_install.adf",
            "drivers/commodore_a2090b_install.adf",
            "drivers/commodore_a2091_install.adf",
            "drivers/commodore_a4091_install.adf",
            "drivers/commodore_a570_install.adf",
            "drivers/commodore_cdtv_scsi_install.adf",
            "drivers/commodore_cd32_fmv_install.adf",
        };
        do_insert_adf(0, resolve_asset(kCbmDrvFiles[id - kIdDrvCbmA2090]), true);
      } else if (id >= kIdManCbmA2090 && id <= kIdManCbmCd32Fmv) {
        static const char* kCbmManFiles[10] = {
            "manuals/commodore_a2090_manual.txt",
            "manuals/commodore_a2090a_manual.txt",
            "manuals/commodore_a2090b_manual.txt",
            "manuals/commodore_a2091_manual.txt",
            "manuals/commodore_a4091_manual.txt",
            "manuals/commodore_a570_manual.txt",
            "manuals/commodore_cdtv_scsi_manual.txt",
            "manuals/commodore_a2031_manual.txt",
            "manuals/commodore_a520_manual.txt",
            "manuals/commodore_cd32_fmv_manual.txt",
        };
        int idx = id - kIdManCbmA2090;
        open_manual_in_host_viewer(hwnd, kCbmManFiles[idx]);
      }
      if (id >= kIdRtgCardNone && id <= kIdRtgCardLast) {
        int cid = id - kIdRtgCardNone;
        const bool is_a500_series = !g_cfg.a1000 && !g_cfg.a1500 && !g_cfg.a2000 && g_cfg.a2500 == 0 &&
                                    !g_cfg.a600 && !g_cfg.a1200 && !g_cfg.walker && !g_cfg.cdtv && !g_cfg.cd32 &&
                                    g_cfg.a3000 == 0 && g_cfg.a4000 == 0;
        const bool rtg_z2_box = cfg_provides_z2(g_cfg);
        const bool rtg_z3_box = cfg_provides_z3(g_cfg);
        const bool rtg_pci_box = cfg_provides_pci(g_cfg);
        if (cid == 0 || a500::RtgCard::is_compatible(cid, g_cfg.a600, g_cfg.a1200 || g_cfg.walker,
                                                     rtg_z2_box,
                                                     rtg_z3_box || (rtg_pci_box && a500::Machine::is_voodoo_rtg_card(cid)),
                                                     is_a500_series)) {
          g_cfg.rtg_card = cid;
          if (cid > 0) {
            g_cfg.display_input_mode = 0;  // Auto-show RTG display output when an RTG card is selected
          }
          if (cid == static_cast<int>(a500::RtgCardId::Phase5BlizzardVisionPpc) && g_cfg.a1200 && g_cfg.a1200_accel == 0) {
            g_cfg.a1200_accel = 2;  // BlizzardVision PPC attaches to Phase 5 Blizzard PPC
          }
          if (cid == static_cast<int>(a500::RtgCardId::Phase5CyberVisionPpc)) {
            g_cfg.cybervision_ppc = true;
          }
          if (cid == static_cast<int>(a500::RtgCardId::MntZz9000)) {
            if (g_cfg.net_card == 0) g_cfg.net_card = static_cast<int>(a500::NetworkCardId::MntZz9000Net);
            if (g_cfg.usb_io_card == 0) g_cfg.usb_io_card = 19;
            if (g_cfg.audio_card == 0) g_cfg.audio_card = 135;
          }
          save_roms();
          check_ram_menu();
          check_video_menu();
          rebuild();
          trigger_video_input_osd();
        }
      } else if (id == kIdMicronikZ3iEnable) {
        if (g_cfg.a1200) {
          g_cfg.micronik_z3i = !g_cfg.micronik_z3i;
          if (g_cfg.micronik_z3i && g_cfg.busboard_card == 0) g_cfg.busboard_card = 1;
          else if (!g_cfg.micronik_z3i && g_cfg.busboard_card == 1) g_cfg.busboard_card = 0;
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id >= kIdMicronikZ3iRam0 && id <= kIdMicronikZ3iRam8) {
        if (g_cfg.a1200) {
          const int mbs[4] = {0, 2, 4, 8};
          g_cfg.micronik_z3i_ram_mb = mbs[id - kIdMicronikZ3iRam0];
          save_roms();
          check_ram_menu();
          if (g_cfg.micronik_z3i) rebuild();
        }
      } else if (id == kIdMicronikZ3iScsi) {
        if (g_cfg.a1200) {
          g_cfg.micronik_z3i_scsi = !g_cfg.micronik_z3i_scsi;
          save_roms();
          check_ram_menu();
          if (g_cfg.micronik_z3i) rebuild();
        }
      } else if (id == kIdMicronikZ3iDrv0) {
        do_insert_adf(0, resolve_asset("drivers/micronik_1200_z3i_install.adf", "disks/MicronikA1200Z-3i-105.adf"), true);
      } else if (id == kIdMicronikZ3iDms1) {
        do_insert_adf(1, resolve_asset("drivers/MicronikA1200Z-3i-105.dms", "disks/MicronikA1200Z-3i-105.dms"), true);
      } else if (id == kIdMicronikZ3iMan) {
        open_manual_in_host_viewer(hwnd, "manuals/micronik_1200_z3i_manual.txt");
      } else if (id == kIdMicronikZ3iPdf1 || id == kIdMicronikZ3iPdf2) {
        const char* pfile = (id == kIdMicronikZ3iPdf1) ? "manuals/MicronikA1200Z-3i.pdf"
                                                       : "manuals/MicronikA1200_Z1i_Z2i_Z-3i_Jumpers.pdf";
        open_manual_in_host_viewer(hwnd, pfile);
      } else if (id == kIdRtgMountPromLha) {
        do_insert_adf(1, resolve_asset("drivers/Prometheus_Update-25.lha", "disks/Prometheus_Update-25.lha"), true);
      } else if (id == kIdRtgMountVoodooLha) {
        do_insert_adf(1, resolve_asset("drivers/Voodoo.lha", "disks/Voodoo.lha"), true);
      } else if (id == kIdRtgMountWarp3dLha) {
        do_insert_adf(1, resolve_asset("drivers/Warp3D-4.2a.lha", "disks/Warp3D-4.2a.lha"), true);
      } else if (id == kIdRtgMountWarp3dPpc) {
        do_insert_adf(1, resolve_asset("drivers/Warp3D_CPU_PPC.lha", "disks/Warp3D_CPU_PPC.lha"), true);
      } else if (id == kIdRtgInsertWarp3dAdf) {
        do_insert_adf(0, resolve_asset("disks/Warp3D_v4.2a_PPC_Install.adf", "drivers/warp3d_v42a_ppc_install.adf"), true);
      } else if (id == kIdRtgInsertP96Adf) {
        do_insert_adf(0, resolve_asset("disks/Picasso96_Install.adf", "drivers/picasso96_install.adf"), true);
      } else if (id == kIdRtgInsertCgx3Adf) {
        do_insert_adf(0, resolve_asset("disks/CyberGraphX_v3_Install.adf", "drivers/cybergraphx_v3_install.adf"), true);
      } else if (id == kIdRtgInsertCgx4Adf) {
        do_insert_adf(0, resolve_asset("disks/CyberGraphX_v4_Install.adf", "drivers/cybergraphx_v4_install.adf"), true);
      } else if (id == kIdRtgMountCgx3Lha) {
        do_insert_adf(1, resolve_asset("disks/CyberGraphX3.lha", "drivers/CyberGraphX3.lha"), true);
      } else if (id >= kIdRtgVramDef && id <= kIdRtgVram64) {
        const int vms[8] = {0, 1, 2, 4, 8, 16, 32, 64};
        g_cfg.rtg_vram_mb = vms[id - kIdRtgVramDef];
        save_roms();
        check_ram_menu();
        if (g_cfg.rtg_card != 0) rebuild();
      } else if (id == kIdRtgInsertDrv0 || id == kIdRtgInsertDrv1) {
        if (const auto* rinf = a500::RtgCard::card_info(g_cfg.rtg_card)) {
          do_insert_adf(id == kIdRtgInsertDrv1 ? 1 : 0, resolve_asset(rinf->driver_adf), true);
        }
      } else if (id > kIdRtgDrvBase && id <= kIdRtgDrvBase + a500::RtgCard::kCardCount) {
        if (const auto* rinf = a500::RtgCard::card_info(id - kIdRtgDrvBase)) {
          do_insert_adf(0, resolve_asset(rinf->driver_adf), true);
        }
      } else if (id == kIdRtgMountLhaP2) {
        do_insert_adf(1, resolve_asset("drivers/PicassoII-121.lha"), true);
      } else if (id == kIdRtgMountLhaP4) {
        do_insert_adf(1, resolve_asset("drivers/P4Update-74.lha"), true);
      } else if (id == kIdRtgMountLhaRet) {
        do_insert_adf(1, resolve_asset("drivers/Retina-23.lha"), true);
      } else if (id == kIdRtgMountLhaSaga) {
        do_insert_adf(1, resolve_asset("drivers/SAGADriver.lha"), true);
      } else if (id == kIdRtgMountLhaP96) {
        do_insert_adf(1, resolve_asset("drivers/Picasso96.lha"), true);
      } else if (id == kIdRtgViewManual || (id > kIdRtgManBase && id <= kIdRtgManBase + a500::RtgCard::kCardCount)) {
        int cid = (id == kIdRtgViewManual) ? g_cfg.rtg_card : (id - kIdRtgManBase);
        if (const auto* rinf = a500::RtgCard::card_info(cid)) {
          open_manual_in_host_viewer(hwnd, rinf->manual_txt);
        }
      } else if (id == kIdRtgViewPdf) {
        if (const auto* rinf = a500::RtgCard::card_info(g_cfg.rtg_card);
            rinf && rinf->manual_pdf && rinf->manual_pdf[0] != '\0') {
          open_manual_in_host_viewer(hwnd, rinf->manual_pdf);
        }
      } else if (id == kIdRtgOpenFolder) {
        std::string dir = resolve_asset("manuals");
        if (dir.empty()) dir = (exe_dir() / "manuals").string();
        ShellExecuteW(hwnd, L"open", widen(dir).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      } else if (id == kIdOpenExpansionsWindow) {
        if (g_mouse_captured) release_mouse();
        g_exp_saved_cfg = g_cfg;
        a500::expwin::g_exp.get_mac = []() { return g_mac.get(); };
        a500::expwin::open_window(
            hwnd, g_cfg,
            []() { return std::wstring(machine_title(g_cfg)); },
            [hwnd](int cmd) {
              // Stage expansion changes inside the Expansions window without resetting emulation
              // until the user clicks 'SNAPSHOT (DEFAULT)', 'ATTACH', 'ATTACH & RESET', 'CANCEL', or 'RESTORE'.
              bool stage = (cmd != kIdExpWinAdd && cmd != kIdExpWinAddReset &&
                            cmd != kIdExpWinRestore && cmd != kIdExpWinCancel &&
                            cmd != kIdSnapSaveDefault && cmd != kIdOpenModelCarousel);
              if (stage) g_exp_staging_mode = true;
              SendMessageW(hwnd, WM_COMMAND, static_cast<WPARAM>(cmd), 0);
              g_exp_staging_mode = false;
            });
      } else if (id == kIdSnapSaveDefault) {
        // 'SNAPSHOT (DEFAULT)': attaches any staged expansions and saves the exact setup as default on next load
        g_exp_staging_mode = false;
        if (g_mac) {
          g_mac->hot_attach_expansions(g_cfg);
        }
        g_exp_saved_cfg = g_cfg;
        save_default_snapshot();
        check_ram_menu();
        check_video_menu();
        update_window_title();
        sync_disks_window();
        a500::expwin::refresh_window();
        InvalidateRect(hwnd, nullptr, FALSE);
        MessageBoxW(hwnd,
                    L"Saved exact current setup (Amiga model, all attached expansions, PCI busboards/cards, "
                    L"secondary modules, ROMs, disks, hard drives, CPU/FPU/MMU settings, and video output) "
                    L"as the default snapshot for next load.",
                    L"Setup Snapshot Saved as Default", MB_OK | MB_ICONINFORMATION);
      } else if (id == kIdSnapLoadDefault) {
        g_exp_staging_mode = false;
        if (load_default_snapshot()) {
          g_exp_saved_cfg = g_cfg;
          save_roms();
          check_ram_menu();
          check_video_menu();
          if (g_fx) sync_sliders(g_fx);
          rebuild();
          a500::expwin::refresh_window();
          InvalidateRect(hwnd, nullptr, FALSE);
        } else {
          MessageBoxW(hwnd, L"No saved default setup snapshot found yet.", L"Load Default Snapshot",
                      MB_OK | MB_ICONINFORMATION);
        }
      } else if (id == kIdSnapSaveFile) {
        if (g_mouse_captured) release_mouse();
        g_exp_staging_mode = false;
        if (g_mac) {
          g_mac->hot_attach_expansions(g_cfg);
        }
        g_exp_saved_cfg = g_cfg;
        std::error_code ec;
        std::filesystem::path snap_dir = exe_dir() / "snapshots";
        std::filesystem::create_directories(snap_dir, ec);
        wchar_t buf[MAX_PATH] = L"My_Amiga_Setup.a500snap";
        std::wstring init_dir = snap_dir.wstring();
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd;
        ofn.lpstrFilter = L"Amiga Setup Snapshot (*.a500snap)\0*.a500snap\0All Files (*.*)\0*.*\0";
        ofn.lpstrFile = buf;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrInitialDir = init_dir.c_str();
        ofn.lpstrTitle = L"Save Amiga Setup Snapshot (And Set as Default for Next Load)";
        ofn.lpstrDefExt = L"a500snap";
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetSaveFileNameW(&ofn)) {
          std::string chosen = narrow(buf);
          save_snapshot_to_file(chosen);
          save_default_snapshot();
          check_ram_menu();
          check_video_menu();
          update_window_title();
          sync_disks_window();
          a500::expwin::refresh_window();
          InvalidateRect(hwnd, nullptr, FALSE);
        }
      } else if (id == kIdSnapLoadFile) {
        if (g_mouse_captured) release_mouse();
        std::string chosen = open_file(
            hwnd, L"Amiga Setup Snapshot (*.a500snap;*.ini)\0*.a500snap;*.ini\0All Files (*.*)\0*.*\0");
        if (!chosen.empty() && load_snapshot_from_file(chosen)) {
          g_exp_staging_mode = false;
          g_exp_saved_cfg = g_cfg;
          save_default_snapshot();
          check_ram_menu();
          check_video_menu();
          if (g_fx) sync_sliders(g_fx);
          rebuild();
          a500::expwin::refresh_window();
          InvalidateRect(hwnd, nullptr, FALSE);
        }
      } else if (id == kIdExpWinAdd) {
        // 'ATTACH': sets the expansion(s) as attached with NO reset and returns to emulation
        g_exp_staging_mode = false;
        if (g_mac) {
          g_mac->hot_attach_expansions(g_cfg);
        }
        g_exp_saved_cfg = g_cfg;
        save_roms();
        if (std::filesystem::exists(widen(default_snapshot_path()))) {
          save_default_snapshot();
        }
        check_ram_menu();
        update_window_title();
        sync_disks_window();
        a500::expwin::close_window();
        InvalidateRect(hwnd, nullptr, FALSE);
      } else if (id == kIdExpWinAddReset) {
        // 'ATTACH & RESET': resets emulation keeping all added expansions and returns to emulation
        g_exp_staging_mode = false;
        g_exp_saved_cfg = g_cfg;
        save_roms();
        if (std::filesystem::exists(widen(default_snapshot_path()))) {
          save_default_snapshot();
        }
        check_ram_menu();
        rebuild();
        a500::expwin::close_window();
        InvalidateRect(hwnd, nullptr, FALSE);
      } else if (id == kIdExpWinCancel) {
        // 'CANCEL': discards un-attached changes made while the window was open and closes without resetting
        g_exp_staging_mode = false;
        g_cfg = g_exp_saved_cfg;
        save_roms();
        check_ram_menu();
        check_video_menu();
        update_window_title();
        sync_disks_window();
        a500::expwin::close_window();
        InvalidateRect(hwnd, nullptr, FALSE);
      } else if (id == kIdExpWinRestore) {
        // 'RESTORE': sets the current machine model back to default and resets emulation
        g_exp_staging_mode = false;
        int mid = (g_active_model_id != 0) ? g_active_model_id : current_model_id();
        std::error_code ec;
        std::filesystem::remove(widen(model_ini_path(mid)), ec);
        std::filesystem::remove(widen(default_snapshot_path()), ec);
        std::filesystem::remove(exe_dir() / "snapshots" / "default_startup.a500snap", ec);
        apply_model_factory_defaults(mid);
        g_exp_saved_cfg = g_cfg;
        save_roms();
        check_ram_menu();
        check_video_menu();
        if (g_fx) sync_sliders(g_fx);
        rebuild();
        a500::expwin::refresh_window();
        InvalidateRect(hwnd, nullptr, FALSE);
      } else if (id == kIdBrowseExpansionRom) {
        std::string p = open_file(hwnd, L"Amiga Expansion / Firmware ROM (*.rom;*.bin)\0*.rom;*.bin\0All files\0*.*\0");
        if (!p.empty()) {
          if (g_cfg.side == 1) g_cfg.a530_rom = p;
          else if (g_cfg.cdtv || g_cfg.cd32 || g_cfg.side == 3) g_cfg.ext_rom = p;
          else g_cfg.boot_rom = p;
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id >= kIdNetCardNone && id <= kIdNetCardLast) {
        int cid = id - kIdNetCardNone;
        const bool is_a500_series = !g_cfg.a1000 && !g_cfg.a1500 && !g_cfg.a2000 && g_cfg.a2500 == 0 &&
                                    !g_cfg.a600 && !g_cfg.a1200 && !g_cfg.cdtv && !g_cfg.cd32 &&
                                    g_cfg.a3000 == 0 && g_cfg.a4000 == 0;
        const bool net_z2_box = cfg_provides_z2(g_cfg);
        const bool net_z3_box = cfg_provides_z3(g_cfg);
        if (cid == 0 || a500::NetworkCard::is_compatible(cid, is_a500_series, g_cfg.a600, g_cfg.a1200, net_z2_box, net_z3_box)) {
          g_cfg.net_card = cid;
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id == kIdPegRadeon9200 || id == kIdPegRadeon9250) {
        g_cfg.pegasos2_radeon9250 = (id == kIdPegRadeon9250);
        if (!g_exp_staging_mode) {
          save_roms();
          check_ram_menu();
          rebuild();
        }
        update_window_title();
      } else if (id == kIdPegRam512 || id == kIdPegRam1024) {
        g_cfg.pegasos2_ram_mb = (id == kIdPegRam1024) ? 1024 : 512;
        if (!g_exp_staging_mode) {
          save_roms();
          check_ram_menu();
          rebuild();
        }
        update_window_title();
      } else if (id >= kIdSamGfxSm502 && id <= kIdSamSata3114) {
        if (id == kIdSamGfxSm502) g_cfg.sam460_gfx = 0;
        else if (id == kIdSamGfxRad512) g_cfg.sam460_gfx = 1;
        else if (id == kIdSamGfxRad1G) g_cfg.sam460_gfx = 2;
        else if (id == kIdSamClk1100) g_cfg.sam460_cpu_mhz = 1100;
        else if (id == kIdSamClk1150) g_cfg.sam460_cpu_mhz = 1150;
        else if (id == kIdSamAudAlc655) { g_cfg.sam460_envy24ht = false; if (g_cfg.sam460 == 2) g_cfg.sam460 = 1; }
        else if (id == kIdSamAudEnvy24) g_cfg.sam460_envy24ht = true;
        else if (id == kIdSamSata3512) g_cfg.sam460_sata_card = 0;
        else if (id == kIdSamSata3114) g_cfg.sam460_sata_card = 1;
        if (!g_exp_staging_mode) {
          save_roms();
          check_ram_menu();
          rebuild();
        }
        update_window_title();
      } else if (id == kIdBsdSocket) {
        g_cfg.bsdsocket = !g_cfg.bsdsocket;
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id == kIdNetA2065Emu) {
        g_cfg.net_a2065_emu = !g_cfg.net_a2065_emu;
        save_roms();
        check_ram_menu();
        if (g_cfg.net_card == 16) rebuild();
      } else if (id >= kIdNetA560Ram0 && id <= kIdNetA560Ram1024) {
        const int kbs[3] = {0, 512, 1024};
        g_cfg.net_a560_ram_kb = kbs[id - kIdNetA560Ram0];
        save_roms();
        check_ram_menu();
        if (g_cfg.net_card == 4) rebuild();
      } else if (id >= kIdNetQNet1200Ram0 && id <= kIdNetQNet1200Ram8) {
        const int mbs[4] = {0, 2, 4, 8};
        g_cfg.net_qnet1200_ram_mb = mbs[id - kIdNetQNet1200Ram0];
        save_roms();
        check_ram_menu();
        if (g_cfg.net_card == 24) rebuild();
      } else if (id == kIdNetQNet1200Fpu) {
        g_cfg.net_qnet1200_fpu = !g_cfg.net_qnet1200_fpu;
        save_roms();
        check_ram_menu();
        if (g_cfg.net_card == 24) rebuild();
      } else if (id == kIdNetInsertDrv0 || id == kIdNetInsertDrv1) {
        if (const auto* ninf = a500::NetworkCard::card_info(g_cfg.net_card)) {
          do_insert_adf(id == kIdNetInsertDrv1 ? 1 : 0, resolve_asset(ninf->driver_adf), true);
        }
      } else if (id > kIdNetDrvBase && id <= kIdNetDrvBase + a500::NetworkCard::kCardCount) {
        if (const auto* ninf = a500::NetworkCard::card_info(id - kIdNetDrvBase)) {
          do_insert_adf(0, resolve_asset(ninf->driver_adf), true);
        }
      } else if (id == kIdNetMountLhaAriadne) {
        do_insert_adf(1, resolve_asset("drivers/Ariadne_v150.lha"), true);
      } else if (id == kIdNetMountLhaAriadne2) {
        do_insert_adf(1, resolve_asset("drivers/AriadneII_43_12.lha"), true);
      } else if (id == kIdNetMountLhaQuickNet) {
        do_insert_adf(1, resolve_asset("drivers/QuickNet_Libs.lha"), true);
      } else if (id == kIdNetViewManual || (id > kIdNetManBase && id <= kIdNetManBase + a500::NetworkCard::kCardCount)) {
        int cid = (id == kIdNetViewManual) ? g_cfg.net_card : (id - kIdNetManBase);
        if (const auto* ninf = a500::NetworkCard::card_info(cid)) {
          open_manual_in_host_viewer(hwnd, ninf->manual_txt);
        }
      } else if (id == kIdNetViewPdf) {
        if (const auto* ninf = a500::NetworkCard::card_info(g_cfg.net_card);
            ninf && ninf->manual_pdf && ninf->manual_pdf[0] != '\0') {
          open_manual_in_host_viewer(hwnd, ninf->manual_pdf);
        }
      } else if (id >= kIdScsiCardNone && id <= kIdScsiCardLast) {
        int cid = id - kIdScsiCardNone;
        const bool is_a500_series = !g_cfg.a1000 && !g_cfg.a1500 && !g_cfg.a2000 && g_cfg.a2500 == 0 &&
                                    !g_cfg.a600 && !g_cfg.a1200 && !g_cfg.cdtv && !g_cfg.cd32 &&
                                    g_cfg.a3000 == 0 && g_cfg.a4000 == 0;
        const bool z2_box = cfg_provides_z2(g_cfg);
        const bool z3_box = cfg_provides_z3(g_cfg);
        if (cid == 0 || a500::StorageCard::is_compatible(cid, g_cfg.a1000, is_a500_series, g_cfg.a600, g_cfg.a1200,
                                                         z2_box, g_cfg.a3000 != 0 || z3_box, g_cfg.a4000 != 0 || z3_box, g_cfg.cdtv, g_cfg.cd32)) {
          g_cfg.scsi_card = cid;
          const bool pure_floppy = (cid == 7 || cid == 106 || cid == 113 || cid == 116 ||
                                    (cid >= 119 && cid <= 121) || cid == 127);
          if (cid > 0 && !g_cfg.cd32 && !pure_floppy && g_cfg.hdf.empty() && g_cfg.scsi_hd0.empty()) {
            std::string def_fn = default_hdf_filename_for_current_model();
            if (!def_fn.empty()) {
              g_cfg.hdf = resolve_asset(("disks/" + def_fn).c_str());
            }
          }
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id >= kIdScsiCardRam0 && id <= kIdScsiCardRam8) {
        const int mbs[4] = {0, 2, 4, 8};
        g_cfg.scsi_card_ram_mb = mbs[id - kIdScsiCardRam0];
        save_roms();
        check_ram_menu();
        if (g_cfg.scsi_card != 0) rebuild();
      } else if (id == kIdScsiCardInsertDrv0 || id == kIdScsiCardInsertDrv1) {
        if (const auto* sinf = a500::StorageCard::card_info(g_cfg.scsi_card)) {
          do_insert_adf(id == kIdScsiCardInsertDrv1 ? 1 : 0, resolve_asset(sinf->driver_adf), true);
        }
      } else if (id == kIdScsiCardMountPkg) {
        if (const auto* sinf = a500::StorageCard::card_info(g_cfg.scsi_card);
            sinf && sinf->install_pkg && sinf->install_pkg[0] != '\0') {
          std::string pkg_path = resolve_asset(sinf->install_pkg);
          std::string ext = std::filesystem::path(widen(pkg_path)).extension().string();
          for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
          if (ext == ".adf" || ext == ".lha" || ext == ".lzh") {
            do_insert_adf(1, pkg_path, true);
          } else {
            // For .dms or .zip archives, insert the ready-to-use .adf driver disk and open the archive in Explorer
            do_insert_adf(0, resolve_asset(sinf->driver_adf), true);
            ShellExecuteW(hwnd, L"open", widen(pkg_path).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
          }
        }
      } else if (id == kIdScsiCardViewMan) {
        if (const auto* sinf = a500::StorageCard::card_info(g_cfg.scsi_card)) {
          open_manual_in_host_viewer(hwnd, sinf->manual_txt);
        }
      } else if (id == kIdScsiCardViewPdf) {
        if (const auto* sinf = a500::StorageCard::card_info(g_cfg.scsi_card);
            sinf && sinf->manual_pdf && sinf->manual_pdf[0] != '\0') {
          open_manual_in_host_viewer(hwnd, sinf->manual_pdf);
        }
      } else if (id == kIdCatweaselMount0 || id == kIdCatweaselMount1) {
        int unit = (id == kIdCatweaselMount1) ? 1 : 0;
        std::string p = open_file(
            hwnd,
            L"All Catweasel Disk Images (*.adf;*.dms;*.adz;*.cw;*.img;*.ima;*.vfd;*.flp;*.st;*.msa;*.d64;*.d71;*.d81;*.dsk;*.do;*.po;*.nib;*.mac;*.dc42;*.ssd;*.dsd;*.lha)\0"
            L"*.adf;*.dms;*.adz;*.cw;*.img;*.ima;*.vfd;*.flp;*.st;*.msa;*.d64;*.d71;*.d81;*.dsk;*.do;*.po;*.nib;*.mac;*.dc42;*.ssd;*.dsd;*.lha\0"
            L"IBM PC / MS-DOS & Atari ST (*.img;*.ima;*.st;*.msa;*.vfd;*.flp)\0*.img;*.ima;*.st;*.msa;*.vfd;*.flp\0"
            L"Commodore 64 / 128 1541/1571/1581 (*.d64;*.d71;*.d81)\0*.d64;*.d71;*.d81\0"
            L"Apple II & Macintosh (*.dsk;*.do;*.po;*.nib;*.mac;*.dc42)\0*.dsk;*.do;*.po;*.nib;*.mac;*.dc42\0"
            L"Amstrad CPC / Spectrum +3 / Acorn BBC (*.dsk;*.ssd;*.dsd)\0*.dsk;*.ssd;*.dsd\0"
            L"Amiga & Catweasel Extra (*.adf;*.dms;*.adz;*.cw)\0*.adf;*.dms;*.adz;*.cw\0"
            L"All Files (*.*)\0*.*\0");
        if (!p.empty()) {
          do_insert_adf(unit, p, true);
          a500::expwin::refresh_window();
        }
      } else if (id == kIdCatweaselMountSample) {
        auto cw_dir = exe_dir() / "disks" / "catweasel";
        a500::ensure_sample_catweasel_disks(narrow(cw_dir.wstring()));
        wchar_t buf[MAX_PATH] = {};
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd;
        ofn.lpstrFile = buf;
        ofn.nMaxFile = MAX_PATH;
        std::wstring init_dir = cw_dir.wstring();
        ofn.lpstrInitialDir = init_dir.c_str();
        ofn.lpstrTitle = L"Select Catweasel Sample Foreign Disk Image (MS-DOS / Atari ST / C64 / Apple II / Mac / CPC / BBC)";
        ofn.lpstrFilter =
            L"Catweasel Sample Disk Images (*.img;*.ima;*.st;*.msa;*.d64;*.d71;*.d81;*.dsk;*.po;*.mac;*.ssd;*.cw)\0"
            L"*.img;*.ima;*.st;*.msa;*.d64;*.d71;*.d81;*.dsk;*.po;*.mac;*.ssd;*.cw\0"
            L"All Files (*.*)\0*.*\0";
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&ofn)) {
          do_insert_adf(0, narrow(buf), true);
          a500::expwin::refresh_window();
        }
      }
      if (id >= kIdRamCardNone && id <= kIdRamCardLast) {
        int cid = id - kIdRamCardNone;
        const bool is_a500_only = !g_cfg.a1000 && !g_cfg.a1500 && !g_cfg.a2000 && g_cfg.a2500 == 0 && !g_cfg.a500_plus &&
                                  !g_cfg.a600 && !g_cfg.a1200 && !g_cfg.cdtv && !g_cfg.cd32 &&
                                  g_cfg.a3000 == 0 && g_cfg.a4000 == 0;
        const bool z2_box = cfg_provides_z2(g_cfg);
        const bool z3_box = cfg_provides_z3(g_cfg);
        if (cid == 0 || a500::RamCard::is_compatible(cid, g_cfg.a1000, is_a500_only, g_cfg.a500_plus, g_cfg.a600, g_cfg.a1200,
                                                     z2_box, g_cfg.a3000 != 0 || z3_box, g_cfg.a4000 != 0 || z3_box, g_cfg.cdtv, g_cfg.cd32)) {
          g_cfg.ram_card = cid;
          if (const auto* rinf = a500::RamCard::card_info(cid)) {
            g_cfg.ram_card_kb = rinf->default_kb;
            g_cfg.ram_card_pcmcia_ok = false;
            g_cfg.ram_card_fpu = false;
            g_cfg.ram_card_fpu_mhz = 25;
          } else {
            g_cfg.ram_card_kb = 0;
            g_cfg.ram_card_pcmcia_ok = false;
            g_cfg.ram_card_fpu = false;
          }
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id >= kIdRamCardSz0 && id <= kIdRamCardSz5) {
        if (const auto* rinf = a500::RamCard::card_info(g_cfg.ram_card)) {
          int si = id - kIdRamCardSz0;
          if (rinf->sizes_kb[si] > 0) {
            g_cfg.ram_card_kb = rinf->sizes_kb[si];
            save_roms();
            check_ram_menu();
            rebuild();
          }
        }
      } else if (id == kIdRamCardPcmcia) {
        g_cfg.ram_card_pcmcia_ok = !g_cfg.ram_card_pcmcia_ok;
        save_roms();
        check_ram_menu();
        if (g_cfg.ram_card != 0) rebuild();
      } else if (id == kIdRamCardFpu) {
        g_cfg.ram_card_fpu = !g_cfg.ram_card_fpu;
        save_roms();
        check_ram_menu();
        if (g_cfg.ram_card != 0) rebuild();
      } else if (id >= kIdRamCardFpuMhz0 && id <= kIdRamCardFpuMhz5) {
        const int fmhz[6] = {14, 16, 25, 33, 40, 50};
        g_cfg.ram_card_fpu = true;
        g_cfg.ram_card_fpu_mhz = fmhz[id - kIdRamCardFpuMhz0];
        save_roms();
        check_ram_menu();
        if (g_cfg.ram_card != 0) rebuild();
      } else if (id == kIdRamCardInsertDrv0 || id == kIdRamCardInsertDrv1) {
        if (const auto* rinf = a500::RamCard::card_info(g_cfg.ram_card)) {
          do_insert_adf(id == kIdRamCardInsertDrv1 ? 1 : 0, resolve_asset(rinf->driver_adf), true);
        }
      } else if (id == kIdRamCardMountPkg) {
        if (const auto* rinf = a500::RamCard::card_info(g_cfg.ram_card);
            rinf && rinf->install_pkg && rinf->install_pkg[0] != '\0') {
          std::string pkg_path = resolve_asset(rinf->install_pkg);
          std::string ext = std::filesystem::path(widen(pkg_path)).extension().string();
          for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
          if (ext == ".adf" || ext == ".lha" || ext == ".lzh") {
            do_insert_adf(1, pkg_path, true);
          } else {
            do_insert_adf(0, resolve_asset(rinf->driver_adf), true);
            ShellExecuteW(hwnd, L"open", widen(pkg_path).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
          }
        }
      } else if (id == kIdRamCardViewMan) {
        if (const auto* rinf = a500::RamCard::card_info(g_cfg.ram_card)) {
          open_manual_in_host_viewer(hwnd, rinf->manual_txt);
        }
      } else if (id == kIdRamCardViewPdf) {
        if (const auto* rinf = a500::RamCard::card_info(g_cfg.ram_card);
            rinf && rinf->manual_pdf && rinf->manual_pdf[0] != '\0') {
          open_manual_in_host_viewer(hwnd, rinf->manual_pdf);
        }
      }
      if (id >= kIdAudioCardNone && id <= kIdAudioCardLast) {
        int cid = id - kIdAudioCardNone;
        const bool is_a500_series = !g_cfg.a1000 && !g_cfg.a1500 && !g_cfg.a2000 && g_cfg.a2500 == 0 &&
                                    !g_cfg.a600 && !g_cfg.a1200 && !g_cfg.cdtv && !g_cfg.cd32 &&
                                    g_cfg.a3000 == 0 && g_cfg.a4000 == 0;
        const bool z2_box = cfg_provides_z2(g_cfg);
        const bool z3_box = cfg_provides_z3(g_cfg);
        if (cid == 0 || a500::AudioCard::is_compatible(cid, g_cfg.a1000, is_a500_series, g_cfg.a600, g_cfg.a1200,
                                                       z2_box, g_cfg.a3000 != 0 || z3_box, g_cfg.a4000 != 0 || z3_box, g_cfg.cdtv, g_cfg.cd32)) {
          g_cfg.audio_card = cid;
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id >= kIdAudioSrcMic && id <= kIdAudioSrcPaula) {
        g_cfg.audio_sampler_source = id - kIdAudioSrcMic;
        if (g_mac) g_mac->audio_exp().set_sampler_source(g_cfg.audio_sampler_source);
        save_roms();
        check_ram_menu();
      } else if (id >= kIdAudioGain50 && id <= kIdAudioGain200) {
        const int gains[4] = {50, 100, 150, 200};
        g_cfg.audio_gain_pct = gains[id - kIdAudioGain50];
        if (g_mac) g_mac->audio_exp().set_input_gain_pct(g_cfg.audio_gain_pct);
        save_roms();
        check_ram_menu();
      } else if (id == kIdAudioInsertDrv0 || id == kIdAudioInsertDrv1) {
        if (const auto* ainf = a500::AudioCard::card_info(g_cfg.audio_card)) {
          do_insert_adf(id == kIdAudioInsertDrv1 ? 1 : 0, resolve_asset(ainf->driver_adf), true);
        }
      } else if (id == kIdAudioMountPkg) {
        if (const auto* ainf = a500::AudioCard::card_info(g_cfg.audio_card);
            ainf && ainf->install_pkg && ainf->install_pkg[0] != '\0') {
          std::string pkg_path = resolve_asset(ainf->install_pkg);
          std::string ext = std::filesystem::path(widen(pkg_path)).extension().string();
          for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
          if (ext == ".adf" || ext == ".lha" || ext == ".lzh") {
            do_insert_adf(1, pkg_path, true);
          } else {
            do_insert_adf(0, resolve_asset(ainf->driver_adf), true);
            ShellExecuteW(hwnd, L"open", widen(pkg_path).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
          }
        }
      } else if (id == kIdAudioViewMan) {
        if (const auto* ainf = a500::AudioCard::card_info(g_cfg.audio_card)) {
          open_manual_in_host_viewer(hwnd, ainf->manual_txt);
        }
      } else if (id == kIdAudioViewPdf) {
        if (const auto* ainf = a500::AudioCard::card_info(g_cfg.audio_card);
            ainf && ainf->manual_pdf && ainf->manual_pdf[0] != '\0') {
          open_manual_in_host_viewer(hwnd, ainf->manual_pdf);
        }
      }
      if ((id >= kIdA4kAccNone && id <= kIdA4kAccCsPpc) ||
          (id >= kIdA4kAccExtraBase && id <= kIdA4kAccExtraLast)) {
        if (g_cfg.a4000 != 0) {
          g_cfg.a4000_accel = (id >= kIdA4kAccExtraBase)
                                  ? (12 + (id - kIdA4kAccExtraBase))
                                  : (id - kIdA4kAccNone);
          if (g_cfg.a4000_accel != 0) g_cfg.misc_proc_card = 0;
          if (g_cfg.a4000_accel == 1) {  // Apollo Vampire V4
            if (g_cfg.rtg_card == 0) g_cfg.rtg_card = static_cast<int>(a500::RtgCardId::ApolloVampireV4Saga);
            g_cfg.display_input_mode = 0;
          } else if (g_cfg.a4000_accel == 5) {  // G-Force 040
            g_cfg.a4000_accel_mhz = 33;
            if (g_cfg.a4000_accel_ram_mb > 64) g_cfg.a4000_accel_ram_mb = 16;
          } else if (g_cfg.a4000_accel == 6 || g_cfg.a4000_accel == 8 || g_cfg.a4000_accel == 9) {
            g_cfg.a4000_accel_mhz = 50;
            if (g_cfg.a4000_accel_ram_mb < 16) g_cfg.a4000_accel_ram_mb = 32;
          } else if (g_cfg.a4000_accel == 7) {  // Blizzard 4030
            g_cfg.a4000_accel_mhz = 50;
          } else if (g_cfg.a4000_accel == 10 || g_cfg.a4000_accel == 11) {  // CyberStorm Mk III / PPC
            g_cfg.a4000_accel_mhz = 50;
            if (g_cfg.a4000_accel_ram_mb < 32) g_cfg.a4000_accel_ram_mb = 64;
          } else if (g_cfg.a4000_accel == 12 || g_cfg.a4000_accel == 16) {  // A3630 / PowerUp Proto 1
            g_cfg.a4000_accel_mhz = 25;
            g_cfg.a4000_accel_ram_mb = 0;
          } else if (g_cfg.a4000_accel == 13) {  // Quikpak / Eagle 060
            g_cfg.a4000_accel_mhz = 56;
            g_cfg.a4000_accel_ram_mb = 64;
          } else if (g_cfg.a4000_accel == 14) {  // Hardital PowerChanger 040
            g_cfg.a4000_accel_mhz = 28;
            g_cfg.a4000_accel_ram_mb = 0;
          } else if (g_cfg.a4000_accel == 15 || g_cfg.a4000_accel == 17) {  // PowerUp Dev Board / Proto 2
            g_cfg.a4000_accel_mhz = 50;
            g_cfg.ppc_mhz = 150;
            g_cfg.a4000_accel_ram_mb = 64;
          } else if (g_cfg.a4000_accel == 18) {  // Sonnet QuadDoubler 50
            g_cfg.a4000_accel_mhz = 50;
            g_cfg.a4000_accel_ram_mb = 0;
          } else if (g_cfg.a4000_accel == 19) {  // MacroSystem Warp Engine
            g_cfg.a4000_accel_mhz = 40;
            g_cfg.a4000_accel_ram_mb = 64;
          } else if (g_cfg.a4000_accel == 20) {  // RCS X-Calibur
            g_cfg.a4000_accel_mhz = 33;
            g_cfg.a4000_accel_ram_mb = 64;
          }
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id == kIdA4kAccDrv0 || id == kIdA4kAccDrv1 || id == kIdA4kAccPkg ||
                 id == kIdA4kAccMan || id == kIdA4kAccPdf) {
        // Map a4000_accel (1..20) to its corresponding MiscProcCard ID (159..176)
        static const int kA4kAccToCardId[21] = {
            0, 0, 160, 161, 161, 168, 169, 162, 163, 164, 165, 166,
            159, 167, 170, 171, 172, 173, 174, 175, 176};
        int cid = (g_cfg.a4000_accel >= 1 && g_cfg.a4000_accel <= 20) ? kA4kAccToCardId[g_cfg.a4000_accel] : 0;
        if (const auto* minf = a500::MiscProcCard::card_info(cid)) {
          if (id == kIdA4kAccDrv0 || id == kIdA4kAccDrv1) {
            do_insert_adf((id == kIdA4kAccDrv0) ? 0 : 1, resolve_asset(minf->driver_adf), false);
          } else if (id == kIdA4kAccPkg && minf->install_pkg && minf->install_pkg[0] != '\0') {
            do_insert_adf(0, resolve_asset(minf->install_pkg), false);
          } else if (id == kIdA4kAccMan && minf->manual_txt && minf->manual_txt[0] != '\0') {
            open_manual_in_host_viewer(hwnd, minf->manual_txt);
          } else if (id == kIdA4kAccPdf && minf->manual_pdf && minf->manual_pdf[0] != '\0') {
            open_manual_in_host_viewer(hwnd, minf->manual_pdf);
          }
        }
      } else if (id >= kIdA4kAccRam0 && id <= kIdA4kAccRam128) {
        if (g_cfg.a4000 != 0) {
          const int mb[9] = {0, 1, 2, 4, 8, 16, 32, 64, 128};
          g_cfg.a4000_accel_ram_mb = mb[id - kIdA4kAccRam0];
          save_roms();
          check_ram_menu();
          if (g_cfg.a4000_accel != 0) rebuild();
        }
      } else if (id >= kIdA4kAccMhz25 && id <= kIdA4kAccMhz66) {
        if (g_cfg.a4000 != 0) {
          const int mhzs[7] = {25, 28, 33, 40, 50, 60, 66};
          g_cfg.a4000_accel_mhz = mhzs[id - kIdA4kAccMhz25];
          save_roms();
          check_ram_menu();
          if (g_cfg.a4000_accel != 0) rebuild();
        }
      } else if (id >= kIdA4kFast2 && id <= kIdA4kFast16) {
        if (g_cfg.a4000 != 0) {
          const int mb[4] = {2, 4, 8, 16};
          g_cfg.a4000_ram_mb = mb[id - kIdA4kFast2];
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id == kIdCsCpu040 || id == kIdCsCpu060) {
        g_cfg.cstorm_68k_type = (id == kIdCsCpu060) ? 1 : 0;
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdPpcMhz150 && id <= kIdPpcMhz233) {
        const int pmhz[4] = {150, 180, 200, 233};
        g_cfg.ppc_mhz = pmhz[id - kIdPpcMhz150];
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id == kIdCvPpcEnable) {
        g_cfg.cybervision_ppc = !g_cfg.cybervision_ppc;
        if (g_cfg.cybervision_ppc) {
          g_cfg.display_input_mode = 0;
        }
        save_roms();
        check_ram_menu();
        check_video_menu();
        rebuild();
        trigger_video_input_osd();
      } else if (id == kIdAccelScsiEnable) {
        g_cfg.accel_scsi_enabled = !g_cfg.accel_scsi_enabled;
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id == kIdScsiHd0Attach || id == kIdScsiHd1Attach) {
        std::string p = open_hard_disk(hwnd);
        if (!p.empty() && assign_disk(hwnd, id == kIdScsiHd0Attach ? g_cfg.scsi_hd0 : g_cfg.scsi_hd1, p)) {
          g_cfg.accel_scsi_enabled = true;
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id == kIdScsiHdRo || id == kIdScsiHdRo + 1) {
        bool& flag = id == kIdScsiHdRo ? g_cfg.scsi_hd0_ro : g_cfg.scsi_hd1_ro;
        flag = !flag;
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id == kIdScsiHd0Detach || id == kIdScsiHd1Detach) {
        if (id == kIdScsiHd0Detach) g_cfg.scsi_hd0.clear();
        else g_cfg.scsi_hd1.clear();
        if (id == kIdScsiHd1Detach) g_cfg.no_work_disk = true;
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdMkScsiHdf20 && id <= kIdMkScsiHdf500) {
        const int sz_mbs[5] = {20, 40, 80, 160, 500};
        const int sz_mb = sz_mbs[id - kIdMkScsiHdf20];
        wchar_t buf[MAX_PATH] = {};
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd;
        ofn.lpstrFile = buf;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrFilter = L"SCSI HDF (*.hdf)\0*.hdf\0";
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetSaveFileNameW(&ofn)) {
          std::string path = narrow(buf);
          if (path.size() < 4 || _stricmp(path.c_str() + path.size() - 4, ".hdf") != 0) path += ".hdf";
          if (a500::create_hdf(path, sz_mb, true, false, "SDH0", true)) {
            if (g_cfg.scsi_hd0.empty()) g_cfg.scsi_hd0 = path;
            else g_cfg.scsi_hd1 = path;
            g_cfg.accel_scsi_enabled = true;
            save_roms();
            check_ram_menu();
            rebuild();
          }
        }
      } else if (id == kIdMmuMapRom) {
        if ((g_cfg.a600 && (g_cfg.a600_accel == 2 || g_cfg.a600_accel == 3)) ||
            (g_cfg.a1200 && g_cfg.a1200_accel >= 1) || g_cfg.a3000 != 0 || g_cfg.a4000 != 0 ||
            (g_cfg.a2500 != 0 && g_cfg.a2500_cpu == 1) || g_cfg.misc_proc_card > 0) {
          g_cfg.mmu_maprom = !g_cfg.mmu_maprom;
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id >= kIdPcmciaNone && id <= kIdPcmciaWifi) {
        if (g_cfg.a600 || g_cfg.a1200) {
          if (id == kIdPcmciaNone) {
            g_cfg.pcmcia_type = 0;
          } else if (id >= kIdPcmciaSram1 && id <= kIdPcmciaSram4) {
            const int mb[3] = {1, 2, 4};
            g_cfg.pcmcia_type = 1;
            g_cfg.pcmcia_size_mb = mb[id - kIdPcmciaSram1];
          } else if (id >= kIdPcmciaFlash1 && id <= kIdPcmciaFlash4) {
            const int mb[3] = {1, 2, 4};
            g_cfg.pcmcia_type = 2;
            g_cfg.pcmcia_size_mb = mb[id - kIdPcmciaFlash1];
          } else if (id == kIdPcmciaWifi) {
            g_cfg.pcmcia_type = 3;
          }
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id == kIdPcmciaFlashFile) {
        if (g_cfg.a600 || g_cfg.a1200) {
          std::string p = open_file(hwnd, L"Binary Flash Image (*.bin;*.img)\0*.bin;*.img\0All\0*.*\0");
          if (!p.empty()) {
            g_cfg.pcmcia_flash = p;
            save_roms();
            rebuild();
          }
        }
      } else if (id == kIdA570Ram2MB) {
        g_cfg.a570_ram_2mb = !g_cfg.a570_ram_2mb;
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id == kIdA570UtilDisk) {
        g_cfg.df0_enabled = true;
        g_cfg.df0 = resolve_asset("disks/a570_util.adf");
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id == kIdA3000Clk16 || id == kIdA3000Clk25 || id == kIdA3000Clk33) {
        if (g_cfg.a3000 != 0) {
          g_cfg.a3000_mhz = (id == kIdA3000Clk16) ? 16 : (id == kIdA3000Clk33 ? 33 : 25);
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id == kIdA3000Chip1 || id == kIdA3000Chip2) {
        if (g_cfg.a3000 != 0) {
          g_cfg.a3000_chip_mb = (id == kIdA3000Chip1) ? 1 : 2;
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id >= kIdA3000Fast2 && id <= kIdA3000Fast16) {
        if (g_cfg.a3000 != 0) {
          const int mb[4] = {2, 4, 8, 16};
          g_cfg.a3000_ram_mb = mb[id - kIdA3000Fast2];
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id >= kIdA3000Z3_0 && id <= kIdA3000Z3_64) {
        if (g_cfg.a3000 != 0) {
          const int mb[5] = {0, 8, 16, 32, 64};
          g_cfg.z3_ram_mb = mb[id - kIdA3000Z3_0];
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id == kIdAmberFlicker) {
        if (g_cfg.a3000 != 0) {
          g_cfg.amber = !g_cfg.amber;
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id == kIdHdFloppy) {
        g_cfg.hd_floppy = !g_cfg.hd_floppy;
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id == kIdA3000Tiga) {
        if (g_cfg.a3000 != 0) {
          g_cfg.tiga = !g_cfg.tiga;
          save_roms();
          check_ram_menu();
          rebuild();
        }
      } else if (id == kIdA3000TapeFile) {
        if (g_cfg.a3000 != 0 || g_cfg.a2500 == 3) {
          std::string p = open_file(hwnd, L"SCSI Tape Image (*.tap;*.img;*.bin)\0*.tap;*.img;*.bin\0All\0*.*\0");
          if (!p.empty()) {
            g_cfg.tape_path = p;
            save_roms();
            rebuild();
          }
        }
      } else if (id == kIdMoAttach) {
        std::string p = open_file(hwnd, L"MO Disc Image (*.mo;*.img;*.iso;*.hdf)\0*.mo;*.img;*.iso;*.hdf\0All\0*.*\0");
        if (!p.empty()) {
          g_cfg.mo_path = p;
          if (g_mac) g_mac->mo_drive().attach(p, g_cfg.mo_ro);
          save_roms();
          check_ram_menu();
        }
      } else if (id == kIdMoEject) {
        g_cfg.mo_path.clear();
        if (g_mac) g_mac->mo_drive().eject();
        save_roms();
        check_ram_menu();
      } else if (id == kIdSideHd || id == kIdSideA530 || id == kIdSideNone || id == kIdSideA570) {
        const bool is_a500_series = !g_cfg.a1000 && !g_cfg.a1500 && !g_cfg.a2000 && g_cfg.a2500 == 0 &&
                                    !g_cfg.a600 && !g_cfg.a1200 && !g_cfg.cdtv && g_cfg.a3000 == 0;
        if (!is_a500_series) {
          MessageBoxW(hwnd, L"Side expansion (GVP HD8+, GVP A530, Commodore A570) is for the Amiga 500 series only.",
                      L"Expansion", MB_OK | MB_ICONINFORMATION);
          return 0;
        }
        g_cfg.side = (id == kIdSideA570) ? 3 : (id == kIdSideNone ? 2 : (id == kIdSideA530 ? 1 : 0));
        if (g_cfg.side == 3) {
          g_cfg.a1000 = false;
          g_cfg.a600 = false;
          g_cfg.a1200 = false;
          g_cfg.cdtv = false;
          g_cfg.a3000 = 0;
          g_cfg.a600_accel = 0;
          g_cfg.cdrom_enabled = true;
          g_cfg.hdf.clear();
          g_cfg.hd1.clear();
          if (g_cfg.ext_rom.empty()) {
            g_cfg.ext_rom = resolve_asset("roms/cdtv_ext.rom", "cdtv_ext.rom");
            if (g_cfg.ext_rom.empty()) g_cfg.ext_rom = resolve_asset("roms/cdtv.rom", "cdtv.rom");
          }
          g_cfg.df0.clear();
          g_cfg.df1.clear();
          g_cfg.cdrom.clear();
          save_roms();
          check_ram_menu();
          rebuild();
        } else if (g_cfg.side == 0) {
          g_cfg.a1000 = false;
          g_cfg.a600 = false;
          g_cfg.a1200 = false;
          g_cfg.a600_accel = 0;
          g_cfg.a500_plus = false;
          g_cfg.slow_ram = true;
          if (g_cfg.gvp_ram_mb == 0) g_cfg.gvp_ram_mb = 2;
          g_cfg.kickstart = resolve_asset("roms/kick13.rom", "kick13.rom");
          if (g_cfg.boot_rom.empty()) g_cfg.boot_rom = resolve_asset("roms/guru/gururomgvp.bin");
          g_cfg.df0.clear();
          g_cfg.hdf = resolve_asset("disks/hd8plus.hdf");
        } else if (g_cfg.side == 1) {
          g_cfg.a1000 = false;
          g_cfg.a600 = false;
          g_cfg.a1200 = false;
          g_cfg.a600_accel = 0;
          g_cfg.a500_plus = true;
          g_cfg.slow_ram = false;
          g_cfg.fpu = true;
          if (g_cfg.a530_ram_mb == 0) g_cfg.a530_ram_mb = 4;
          g_cfg.kickstart = resolve_asset("roms/kick205.rom", "kick205.rom");
          if (g_cfg.a530_rom.empty()) g_cfg.a530_rom = resolve_asset("roms/guru/gururomgvp.bin");
          g_cfg.df0.clear();
          g_cfg.hdf = resolve_asset("disks/a530.hdf");
        } else {
          if (!g_cfg.a600 && !g_cfg.a1200) g_cfg.hdf.clear();
          g_cfg.df0.clear();
          g_cfg.df1.clear();
        }
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdRomA1000Boot && id <= kIdRomKick32_Walker) {
        if (id == kIdRomA1000Boot) {
          g_cfg.a1000 = true;
          g_cfg.a500_plus = false;
          g_cfg.a600 = false;
          g_cfg.a1200 = false;
          g_cfg.slow_ram = false;
          g_cfg.kickstart = resolve_asset("roms/kick_a1000_boot.rom", "kick_a1000_boot.rom");
        } else if (id == kIdRomKick11) {
          g_cfg.kickstart = resolve_asset("roms/kick11.rom", "kick11.rom");
        } else if (id == kIdRomKick12) g_cfg.kickstart = resolve_asset("roms/kick12.rom", "kick12.rom");
        else if (id == kIdRomKick13) g_cfg.kickstart = resolve_asset("roms/kick13.rom", "kick13.rom");
        else if (id == kIdRomKick204) g_cfg.kickstart = resolve_asset("roms/kick204.rom", "kick204.rom");
        else if (id == kIdRomKick205) g_cfg.kickstart = resolve_asset("roms/kick205.rom", "kick205.rom");
        else if (id == kIdRomKick31) g_cfg.kickstart = resolve_asset("roms/kick31_a600.rom", "kick31_a600.rom");
        else if (id == kIdRomKick30_A1200) g_cfg.kickstart = resolve_asset("roms/kick30_a1200.rom", "kick30_a1200.rom");
        else if (id == kIdRomKick31_A1200) g_cfg.kickstart = resolve_asset("roms/kick31_a1200.rom", "kick31_a1200.rom");
        else if (id == kIdRomKick31_A3000) g_cfg.kickstart = resolve_asset("roms/kick31_a3000.rom", "roms/kick31_a600.rom");
        else if (id == kIdRomKick30_A4000) g_cfg.kickstart = resolve_asset("roms/kick30_a4000.rom", "roms/kick31_a4000.rom");
        else if (id == kIdRomKick31_A4000) g_cfg.kickstart = resolve_asset("roms/kick31_a4000.rom", "roms/kick31_a1200.rom");
        else if (id == kIdRomKick31_A4000T) g_cfg.kickstart = resolve_asset("roms/kick31_a4000t.rom", "roms/kick31_a4000.rom");
        else if (id == kIdRomKick32_Walker) g_cfg.kickstart = resolve_asset("roms/kick32_walker.rom", "roms/amiga-os-320-walker.rom");
        g_cfg.ext_rom.clear();
        save_roms();
        check_ram_menu();
        check_kickstart_has_workbench(hwnd, false);
        rebuild();
      } else if (id == kIdFpu) {
        g_cfg.fpu = !g_cfg.fpu;
        CheckMenuItem(g_menu, kIdFpu, MF_BYCOMMAND | (g_cfg.fpu ? MF_CHECKED : MF_UNCHECKED));
        save_roms();
        rebuild();
      } else if (id >= kIdA530Ram && id < kIdA530Ram + 5) {
        const int sizes[5] = {0, 1, 2, 4, 8};
        g_cfg.a530_ram_mb = sizes[id - kIdA530Ram];
        CheckMenuRadioItem(g_menu, kIdA530Ram, kIdA530Ram + 4, id, MF_BYCOMMAND);
        save_roms();
        rebuild();
      } else if (id >= kIdA530Clk && id < kIdA530Clk + 4) {
        const int mhz[4] = {25, 33, 40, 50};
        g_cfg.ec030_mhz = mhz[id - kIdA530Clk];
        g_cfg.fpu_mhz = g_cfg.ec030_mhz;
        CheckMenuRadioItem(g_menu, kIdA530Clk, kIdA530Clk + 3, id, MF_BYCOMMAND);
        rebuild();
      } else if ((id >= kIdPort0 && id < kIdPort0 + 4) || (id >= kIdPort1 && id < kIdPort1 + 4)) {
        bool second = id >= kIdPort1;
        int kind = (second ? id - kIdPort1 : id - kIdPort0);
        if (second) g_cfg.port1 = kind;
        else g_cfg.port0 = kind;
        if (g_mac) g_mac->set_port_device(second ? 1 : 0, kind);
        CheckMenuRadioItem(g_menu, second ? kIdPort1 : kIdPort0, (second ? kIdPort1 : kIdPort0) + 3,
                           second ? kIdPort1 + kind : kIdPort0 + kind, MF_BYCOMMAND);
      } else if (id == kIdCpu7 || id == kIdCpu14 || (id >= kIdCpu28 && id <= kIdCpuJitMax)) {
        g_cfg.cpu_mhz = id == kIdCpuJitMax  ? a500::Config::kJitMax
                        : id == kIdCpuJit66 ? a500::Config::kJit66
                        : id == kIdCpu28    ? 28
                        : id == kIdCpu14    ? 14
                                            : 7;
        if (g_mac) g_mac->set_cpu_mhz(g_cfg.cpu_mhz);
        CheckMenuRadioItem(g_menu, kIdCpu7, kIdCpuJitMax, id, MF_BYCOMMAND);
        save_roms();
        update_window_title();
        InvalidateRect(hwnd, nullptr, FALSE);
      } else if (id >= kIdCpuChoice && id < kIdCpuChoice + a500::kCpuChoices) {
        a500::choose_cpu(g_cfg, static_cast<a500::CpuChoice>(id - kIdCpuChoice));
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdCpuOvrAuto && id <= kIdCpuOvrLast) {
        g_cfg.cpu_override = id - kIdCpuOvrAuto;
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdFpuOvrAuto && id <= kIdFpuOvrLast) {
        g_cfg.fpu_override = id - kIdFpuOvrAuto;
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdMmuOvrAuto && id <= kIdMmuOvrLast) {
        g_cfg.mmu_override = id - kIdMmuOvrAuto;
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdRomSet && id < kIdRomSet + 5) {
        int slot = id - kIdRomSet;
        RomSlot s = rom_slots(g_cfg, slot);
        std::string p = open_file(hwnd, L"ROM image\0*.bin;*.rom;*.hex\0All files\0*.*\0");
        if (!p.empty()) {
          a500::RomCheck ck = a500::check_rom_file(p, s.kind);
          if (ck != a500::RomCheck::Ok) {
            MessageBoxW(hwnd, widen(a500::rom_check_text(ck)).c_str(), s.title, MB_OK);
          } else {
            *s.path = p;
            save_roms();
            rebuild();
          }
        }
      } else if (id >= kIdRomBuilt + 2 && id < kIdRomBuilt + 5) {
        const char* built[5] = {"", "", "roms/guru/gururomgvp.bin", "roms/guru/gururomgvp.bin", ""};
        *rom_slots(g_cfg, id - kIdRomBuilt).path = resolve_if_relative(built[id - kIdRomBuilt]);
        save_roms();
        rebuild();
      } else if (id == kIdMkAdf) {
        do_create_blank_adf(hwnd, a500::AdfKind::Ofs, false);
      } else if (id == kIdMkAdfFfs) {
        do_create_blank_adf(hwnd, a500::AdfKind::Ffs, false);
      } else if (id == kIdMkAdfHdFfs) {
        do_create_blank_adf(hwnd, a500::AdfKind::Ffs, true);
      } else if (id == kIdPfsMountDisk) {
        std::string pfs_adf = ensure_pfs3_install_disk();
        if (!pfs_adf.empty()) {
          do_insert_adf(0, pfs_adf, true);
        } else {
          do_insert_adf(0, resolve_asset("disks/pfs3aio.lha", "drivers/pfs3aio.lha"), true);
        }
      } else if (id == kIdPfsMountFullLha) {
        do_insert_adf(1, resolve_asset("disks/PFS3_53.lha", "drivers/PFS3_53.lha"), true);
      } else if (id == kIdPfsMountSalvLha) {
        do_insert_adf(1, resolve_asset("disks/pfssalv2.lha", "drivers/pfssalv2.lha"), true);
      } else if (id == kIdPfsViewManual) {
        open_manual_in_host_viewer(hwnd, "manuals/pfs3_filesystem_manual.txt", "disks/PFS3_Install_Guide.txt");
      } else if (id == kIdMkHdf || id == kIdMkHdf2) {
        wchar_t buf[MAX_PATH] = {};
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd;
        ofn.lpstrFile = buf;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrFilter = L"HDF (*.hdf)\0*.hdf\0";
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetSaveFileNameW(&ofn)) {
          std::string path = narrow(buf);
          if (path.size() < 4 || _stricmp(path.c_str() + path.size() - 4, ".hdf") != 0) path += ".hdf";
          const bool secondary = (id == kIdMkHdf2);
          if (a500::create_hdf(path, 20, true, false, secondary ? "DH1" : "DH0", !secondary)) {
            if (secondary) {
              if (g_cfg.a600) {
                g_cfg.hd1 = path;
              } else {
                MessageBoxW(hwnd,
                            L"Created secondary 20 MB HDF (DH1).\nSwitch Machine to Amiga 600HD to attach HD1.",
                            L"Create disk image", MB_OK | MB_ICONINFORMATION);
              }
            } else {
              g_cfg.hdf = path;
            }
            save_roms();
            check_ram_menu();
            rebuild();
          } else {
            MessageBoxW(hwnd, L"Could not write the image.", L"Create disk image", MB_OK);
          }
        }
      } else if (id == kIdPrnOn) {
        g_cfg.printer = !g_cfg.printer;
        if (g_mac) g_mac->set_printer_enabled(g_cfg.printer);
        CheckMenuItem(g_menu, kIdPrnOn, MF_BYCOMMAND | (g_cfg.printer ? MF_CHECKED : MF_UNCHECKED));
        save_roms();
      } else if (id >= kIdPrnModelBase && id <= kIdPrnModelLast) {
        g_cfg.printer_model = std::clamp(id - kIdPrnModelBase, 0, a500::PrintSpool::kModelCount - 1);
        if (g_print) g_print->set_model(static_cast<a500::PrinterModel>(g_cfg.printer_model));
        CheckMenuRadioItem(g_menu, kIdPrnModelBase, kIdPrnModelLast,
                           kIdPrnModelBase + g_cfg.printer_model, MF_BYCOMMAND);
        save_roms();
      } else if (id == kIdPrnPdfDialog) {
        g_prn_pdf_dialog = !g_prn_pdf_dialog;
        if (g_print) g_print->set_prompt_pdf_dialog(g_prn_pdf_dialog);
        CheckMenuItem(g_menu, kIdPrnPdfDialog, MF_BYCOMMAND | (g_prn_pdf_dialog ? MF_CHECKED : MF_UNCHECKED));
      } else if (id == kIdPrnSaveNow) {
        if (g_print) g_print->flush();
      } else if (id == kIdPrnFolder) {
        BROWSEINFOW bi{};
        bi.hwndOwner = hwnd;
        bi.lpszTitle = L"Folder for PostScript and PDF output";
        bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
        PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
        if (pidl) {
          wchar_t path[MAX_PATH] = {};
          if (SHGetPathFromIDListW(pidl, path)) {
            g_cfg.printer_dir = narrow(path);
            save_roms();
            rebuild();
          }
          CoTaskMemFree(pidl);
        }
      } else if (id == kIdPrnLast) {
        const auto cur_model = static_cast<a500::PrinterModel>(
            std::clamp(g_cfg.printer_model, 0, a500::PrintSpool::kModelCount - 1));
        std::wstring msg = L"Active Printer Model:\n" + widen(a500::PrintSpool::model_name(cur_model)) +
                           L"\n\nOutput folder:\n" + widen(g_cfg.printer_dir.empty() ? "prints" : g_cfg.printer_dir);
        if (g_print && !g_print->pdf_files().empty())
          msg += L"\n\nLast PDF:\n" + widen(g_print->pdf_files().back());
        else if (g_print && !g_print->postscript_files().empty())
          msg += L"\n\nLast PostScript (Ghostscript was not used):\n" + widen(g_print->postscript_files().back());
        else msg += L"\n\nNo job yet. Emulated dot-matrix (Epson/Star), HP DeskJet 500, Canon BJ-10/BJ-200, and PostScript jobs are rendered directly to PDF.";
        MessageBoxW(hwnd, msg.c_str(), L"Printer", MB_OK);
      } else if (id == kIdStatusBar) {
        RECT cr{};
        GetClientRect(hwnd, &cr);
        const int old_vw = cr.right;
        g_status_bar = !g_status_bar;
        CheckMenuItem(g_menu, kIdStatusBar, MF_BYCOMMAND | (g_status_bar ? MF_CHECKED : MF_UNCHECKED));
        if (!IsZoomed(hwnd) && !IsIconic(hwnd) && old_vw > 0) {
          int k = std::max(100, (old_vw + 2) / 4);
          apply_view_resolution(hwnd, k * 4, k * 3);
        } else {
          InvalidateRect(hwnd, nullptr, FALSE);
        }
      } else if (id >= kIdViewResBase && id < kIdViewResBase + kViewResCount) {
        const auto& preset = kViewRes[id - kIdViewResBase];
        apply_view_resolution(hwnd, preset.w, preset.h);
      }
      if (id >= kIdMiscProcNone && id <= kIdMiscProcLast) {
        g_cfg.misc_proc_card = id - kIdMiscProcNone;
        if (g_cfg.misc_proc_card > 0) {
          if (g_cfg.a1200) g_cfg.a1200_accel = 0;
          if (g_cfg.a4000 != 0) g_cfg.a4000_accel = 0;
          if (g_cfg.a3000 != 0) g_cfg.a3000_accel = 0;
        }
        if (const auto* minf = a500::MiscProcCard::card_info(g_cfg.misc_proc_card)) {
          g_cfg.misc_proc_mhz = minf->default_mhz;
          g_cfg.misc_proc_ram_mb = minf->default_ram_mb;
          g_cfg.misc_proc_fpu = (minf->fpu_type != 0);
        } else {
          g_cfg.misc_proc_mhz = 0;
          g_cfg.misc_proc_ram_mb = -1;
        }
        if (a500::MiscProcCard::is_pistorm_card(g_cfg.misc_proc_card)) {
          if (g_cfg.rtg_card == 0) g_cfg.rtg_card = static_cast<int>(a500::RtgCardId::PiStormVideoCore);
          g_cfg.display_input_mode = 0;
          if (g_cfg.net_card == 0) g_cfg.net_card = static_cast<int>(a500::NetworkCardId::PiStormRpiWifi);
          if (g_cfg.audio_card == 0) g_cfg.audio_card = 136;
          if (g_cfg.scsi_card == 0) g_cfg.scsi_card = 229;
          std::string sd_img = resolve_asset("disks/pistorm_rpi3aplus_sdcard.img");
          if (sd_img.empty()) sd_img = (exe_dir() / "disks" / "pistorm_rpi3aplus_sdcard.img").string();
          if (!std::filesystem::exists(widen(sd_img))) {
            a500::create_pistorm_rpi_sdcard_img(sd_img);
          }
        }
        save_roms();
        check_ram_menu();
        check_video_menu();
        rebuild();
        if (a500::MiscProcCard::is_pistorm_card(g_cfg.misc_proc_card)) trigger_video_input_osd();
      } else if (id >= kIdMiscProcMhz0 && id <= kIdMiscProcMhzLast) {
        const int mhz_opts[10] = {7, 14, 17, 20, 25, 30, 40, 50, 66, 100};
        g_cfg.misc_proc_mhz = mhz_opts[id - kIdMiscProcMhz0];
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdMiscProcRam0 && id <= kIdMiscProcRamLast) {
        const int ram_opts[11] = {0, 1, 2, 4, 8, 11, 16, 32, 64, 128, 256};
        g_cfg.misc_proc_ram_mb = ram_opts[id - kIdMiscProcRam0];
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id == kIdMiscProcFpu) {
        g_cfg.misc_proc_fpu = !g_cfg.misc_proc_fpu;
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id == kIdMiscProcDrv0 || id == kIdMiscProcDrv1) {
        if (const auto* minf = a500::MiscProcCard::card_info(g_cfg.misc_proc_card)) {
          if (minf->driver_adf && minf->driver_adf[0] != '\0') {
            do_insert_adf((id == kIdMiscProcDrv0) ? 0 : 1, resolve_asset(minf->driver_adf), false);
          }
        }
      } else if (id == kIdMiscProcPkg) {
        if (const auto* minf = a500::MiscProcCard::card_info(g_cfg.misc_proc_card)) {
          if (minf->install_pkg && minf->install_pkg[0] != '\0') {
            std::string pkg_path = resolve_asset(minf->install_pkg);
            std::string ext = std::filesystem::path(widen(pkg_path)).extension().string();
            for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (ext == ".adf" || ext == ".dms" || ext == ".lha" || ext == ".lzh") {
              do_insert_adf(0, pkg_path, false);
            } else {
              if (minf->driver_adf && minf->driver_adf[0] != '\0') {
                do_insert_adf(0, resolve_asset(minf->driver_adf), false);
              }
              ShellExecuteW(hwnd, L"open", widen(pkg_path).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
          }
        }
      } else if (id == kIdMiscProcMan) {
        if (const auto* minf = a500::MiscProcCard::card_info(g_cfg.misc_proc_card)) {
          if (minf->manual_txt && minf->manual_txt[0] != '\0') {
            open_manual_in_host_viewer(hwnd, minf->manual_txt);
          }
        }
      } else if (id == kIdMiscProcPdf) {
        if (const auto* minf = a500::MiscProcCard::card_info(g_cfg.misc_proc_card)) {
          if (minf->manual_pdf && minf->manual_pdf[0] != '\0') {
            open_manual_in_host_viewer(hwnd, minf->manual_pdf);
          }
        }
      }
      if (id >= kIdUsbIoNone && id <= kIdUsbIoLast) {
        g_cfg.usb_io_card = id - kIdUsbIoNone;
        if (g_cfg.usb_io_card == 17) g_cfg.a2232 = true;
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id == kIdUsbIoAttach) {
        std::string p = open_file(hwnd, L"USB Mass Storage Image (*.img;*.hdf;*.adf)\0*.img;*.hdf;*.adf\0All files\0*.*\0");
        if (!p.empty()) {
          g_cfg.usb_storage_path = p;
          if (g_mac) g_mac->usb_io().attach_usb_storage(p);
          save_roms();
          check_ram_menu();
          a500::expwin::refresh_window();
        }
      } else if (id == kIdUsbIoDetach) {
        g_cfg.usb_storage_path.clear();
        if (g_mac) g_mac->usb_io().detach_usb_storage();
        save_roms();
        check_ram_menu();
        a500::expwin::refresh_window();
      } else if (id == kIdUsbIoDrv0 || id == kIdUsbIoDrv1) {
        if (const auto* uinf = a500::UsbIoCard::card_info(g_cfg.usb_io_card)) {
          if (uinf->driver_adf && uinf->driver_adf[0] != '\0') {
            do_insert_adf((id == kIdUsbIoDrv0) ? 0 : 1, resolve_asset(uinf->driver_adf), false);
          }
        }
      } else if (id == kIdUsbIoPkg) {
        if (const auto* uinf = a500::UsbIoCard::card_info(g_cfg.usb_io_card)) {
          if (uinf->install_pkg && uinf->install_pkg[0] != '\0') {
            do_insert_adf(0, resolve_asset(uinf->install_pkg), false);
          }
        }
      } else if (id == kIdUsbIoMan) {
        if (const auto* uinf = a500::UsbIoCard::card_info(g_cfg.usb_io_card)) {
          if (uinf->manual_txt && uinf->manual_txt[0] != '\0') {
            open_manual_in_host_viewer(hwnd, uinf->manual_txt);
          }
        }
      } else if (id == kIdUsbIoPdf) {
        if (const auto* uinf = a500::UsbIoCard::card_info(g_cfg.usb_io_card)) {
          if (uinf->manual_pdf && uinf->manual_pdf[0] != '\0') {
            open_manual_in_host_viewer(hwnd, uinf->manual_pdf);
          }
        }
      }
      if (id >= kIdBridgeNone && id <= kIdBridgeLast) {
        g_cfg.bridge_card = id - kIdBridgeNone;
        if (g_cfg.bridge_card == 21) g_cfg.pc286 = true;
        if (g_cfg.bridge_card > 0) {
          if (g_cfg.pc_hd_path.empty()) {
            std::string def_pc = resolve_asset("disks/pc_freedos_20mb.img");
            if (def_pc.empty()) def_pc = (exe_dir() / "disks" / "pc_freedos_20mb.img").string();
            g_cfg.pc_hd_path = def_pc;
          }
          if (g_cfg.pc_host_folder.empty()) {
            std::string def_dir = resolve_asset("pc_shared");
            if (def_dir.empty()) def_dir = (exe_dir() / "pc_shared").string();
            g_cfg.pc_host_folder = def_dir;
          }
        }
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id == kIdBridgePcHdC) {
        std::string p = open_file(hwnd, L"PC Hard Disk Image (*.img;*.hdf;*.vhd)\0*.img;*.hdf;*.vhd\0All files\0*.*\0");
        if (!p.empty()) {
          g_cfg.pc_hd_path = p;
          if (g_mac && g_mac->bridge().enabled()) {
            g_mac->bridge().configure(g_cfg.bridge_card, g_cfg.pc_hd_path, g_cfg.pc_host_folder, g_cfg.pc_share_cdrom);
          }
          save_roms();
          a500::expwin::refresh_window();
          a500::expwin::refresh_bridge_console();
        }
      } else if (id == kIdBridgePcHdFreedos) {
        std::string def_pc = resolve_asset("disks/pc_freedos_20mb.img");
        if (def_pc.empty()) def_pc = (exe_dir() / "disks" / "pc_freedos_20mb.img").string();
        a500::create_freedos_20mb_hd(def_pc);
        g_cfg.pc_hd_path = def_pc;
        if (g_mac && g_mac->bridge().enabled()) {
          g_mac->bridge().configure(g_cfg.bridge_card, g_cfg.pc_hd_path, g_cfg.pc_host_folder, g_cfg.pc_share_cdrom);
        }
        save_roms();
        a500::expwin::refresh_window();
        a500::expwin::refresh_bridge_console();
      } else if (id == kIdBridgePcHostD) {
        BROWSEINFOW bi{};
        bi.hwndOwner = hwnd;
        bi.lpszTitle = L"Select Host Folder for 2nd PC Hard Drive (D: Host Transfer Drive)";
        bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
        PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
        if (pidl) {
          wchar_t path[MAX_PATH] = {};
          if (SHGetPathFromIDListW(pidl, path)) {
            g_cfg.pc_host_folder = narrow(path);
            if (g_mac && g_mac->bridge().enabled()) {
              g_mac->bridge().set_pc_host_folder(g_cfg.pc_host_folder);
            }
            save_roms();
            a500::expwin::refresh_window();
            a500::expwin::refresh_bridge_console();
          }
          CoTaskMemFree(pidl);
        }
      } else if (id == kIdBridgePcCdromE) {
        g_cfg.pc_share_cdrom = !g_cfg.pc_share_cdrom;
        if (g_mac && g_mac->bridge().enabled()) {
          g_mac->bridge().set_share_cdrom(g_cfg.pc_share_cdrom);
        }
        save_roms();
        a500::expwin::refresh_window();
        a500::expwin::refresh_bridge_console();
      } else if (id == kIdBridgeOpenConsole) {
        if (g_exp_staging_mode && g_mac && g_cfg.bridge_card > 0) {
          g_mac->hot_attach_expansions(g_cfg);
        }
        a500::expwin::open_bridge_console(hwnd, []() -> a500::Machine* { return g_mac.get(); });
      } else if (id == kIdBridgeDrv0 || id == kIdBridgeDrv1) {
        if (const auto* binf = a500::BridgeBoardCard::card_info(g_cfg.bridge_card)) {
          if (binf->driver_adf && binf->driver_adf[0] != '\0') {
            do_insert_adf((id == kIdBridgeDrv0) ? 0 : 1, resolve_asset(binf->driver_adf), false);
          }
        }
      } else if (id == kIdBridgePkg) {
        if (const auto* binf = a500::BridgeBoardCard::card_info(g_cfg.bridge_card);
            binf && binf->install_pkg && binf->install_pkg[0] != '\0') {
          std::string pkg_path = resolve_asset(binf->install_pkg);
          std::string ext = std::filesystem::path(widen(pkg_path)).extension().string();
          for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
          if (ext == ".adf" || ext == ".lha" || ext == ".lzh") {
            do_insert_adf(0, pkg_path, false);
          } else {
            do_insert_adf(0, resolve_asset(binf->driver_adf), false);
            ShellExecuteW(hwnd, L"open", widen(pkg_path).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
          }
        }
      } else if (id == kIdBridgeMan) {
        if (const auto* binf = a500::BridgeBoardCard::card_info(g_cfg.bridge_card)) {
          if (binf->manual_txt && binf->manual_txt[0] != '\0') {
            open_manual_in_host_viewer(hwnd, binf->manual_txt);
          }
        }
      } else if (id == kIdBridgePdf) {
        if (const auto* binf = a500::BridgeBoardCard::card_info(g_cfg.bridge_card)) {
          if (binf->manual_pdf && binf->manual_pdf[0] != '\0') {
            open_manual_in_host_viewer(hwnd, binf->manual_pdf);
          }
        }
      } else if (id == kIdOpenSharedFolder) {
        std::error_code ec;
        std::filesystem::create_directories(shared_folder(), ec);
        ShellExecuteW(hwnd, L"open", shared_folder().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      } else if (id == kIdAmigaHostFolderAttach) {
        BROWSEINFOW bi{};
        bi.hwndOwner = hwnd;
        bi.lpszTitle = L"Select Host Folder to Mount as AmigaOS Hard Drive (DH1: / HostShared)";
        bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
        PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
        if (pidl) {
          wchar_t path[MAX_PATH] = {};
          if (SHGetPathFromIDListW(pidl, path)) {
            g_cfg.amiga_host_folder = narrow(path);
            save_roms();
            check_ram_menu();
            rebuild();
            a500::expwin::refresh_window();
          }
          CoTaskMemFree(pidl);
        }
      } else if (id == kIdAmigaHostFolderDetach) {
        g_cfg.amiga_host_folder.clear();
        save_roms();
        check_ram_menu();
        rebuild();
        a500::expwin::refresh_window();
      } else if (id == kIdZz9000EnableSuite) {
        if (g_cfg.rtg_card == static_cast<int>(a500::RtgCardId::MntZz9000)) {
          g_cfg.rtg_card = 0;
          if (g_cfg.audio_card == 135) g_cfg.audio_card = 0;
          if (g_cfg.net_card == static_cast<int>(a500::NetworkCardId::MntZz9000Net)) g_cfg.net_card = 0;
          if (g_cfg.usb_io_card == 19) g_cfg.usb_io_card = 0;
        } else {
          g_cfg.rtg_card = static_cast<int>(a500::RtgCardId::MntZz9000);
          g_cfg.display_input_mode = 0;
          g_cfg.audio_card = 135;
          g_cfg.net_card = static_cast<int>(a500::NetworkCardId::MntZz9000Net);
          g_cfg.usb_io_card = 19;
        }
        save_roms();
        check_ram_menu();
        check_video_menu();
        rebuild();
        trigger_video_input_osd();
        a500::expwin::refresh_window();
      } else if (id == kIdZz9000axToggle) {
        g_cfg.audio_card = (g_cfg.audio_card == 135) ? 0 : 135;
        save_roms();
        check_ram_menu();
        rebuild();
        a500::expwin::refresh_window();
      } else if (id == kIdZz9000MountLha) {
        do_insert_adf(1, resolve_asset("drivers/zz9000-drivers-v2.9.1.lha"), true);
      } else if (id == kIdZz9000InsertAdf0) {
        do_insert_adf(0, resolve_asset("drivers/rtg_mnt_zz9000_install.adf"), true);
      } else if (id == kIdZz9000PdfMain || id == kIdZz9000PdfAx || id == kIdZz9000PdfA500) {
        const char* pfile = (id == kIdZz9000PdfMain) ? "manuals/ZZ9000_Manual_R4.pdf"
                          : (id == kIdZz9000PdfAx)   ? "manuals/ZZ9000AX_Audio_Manual_R1.pdf"
                                                     : "manuals/ZZ9500CX_A500_Addendum.pdf";
        std::string pdf_p = resolve_asset(pfile);
        if (!pdf_p.empty()) {
          ShellExecuteW(hwnd, L"open", widen(pdf_p).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
      } else if (id == kIdPiStormEnableSuite) {
        const bool is_a500_s = !g_cfg.a1000 && !g_cfg.a1500 && !g_cfg.a2000 && g_cfg.a2500 == 0 &&
                               !g_cfg.a600 && !g_cfg.a1200 && !g_cfg.cdtv && !g_cfg.cd32 &&
                               g_cfg.a3000 == 0 && g_cfg.a4000 == 0;
        const bool is_a2000_s = g_cfg.a1500 || g_cfg.a2000 || g_cfg.a2500 != 0;
        if (a500::MiscProcCard::is_pistorm_card(g_cfg.misc_proc_card)) {
          g_cfg.misc_proc_card = 0;
          if (g_cfg.rtg_card == static_cast<int>(a500::RtgCardId::PiStormVideoCore)) g_cfg.rtg_card = 0;
          if (g_cfg.net_card == static_cast<int>(a500::NetworkCardId::PiStormRpiWifi)) g_cfg.net_card = 0;
          if (g_cfg.audio_card == 136) g_cfg.audio_card = 0;
          if (g_cfg.scsi_card == 229) g_cfg.scsi_card = 0;
        } else {
          int pi_id = a500::MiscProcCard::default_pistorm_for_model(
              g_cfg.a1000, is_a500_s, g_cfg.a600, g_cfg.a1200, is_a2000_s,
              g_cfg.a3000 != 0, g_cfg.a4000 != 0, g_cfg.cdtv, g_cfg.cd32);
          g_cfg.misc_proc_card = pi_id;
          if (g_cfg.a1200) g_cfg.a1200_accel = 0;
          if (g_cfg.a4000 != 0) g_cfg.a4000_accel = 0;
          if (g_cfg.a3000 != 0) g_cfg.a3000_accel = 0;
          if (const auto* minf = a500::MiscProcCard::card_info(pi_id)) {
            g_cfg.misc_proc_mhz = minf->default_mhz;
            g_cfg.misc_proc_ram_mb = minf->default_ram_mb;
            g_cfg.misc_proc_fpu = true;
          }
          g_cfg.rtg_card = static_cast<int>(a500::RtgCardId::PiStormVideoCore);
          g_cfg.display_input_mode = 0;
          g_cfg.net_card = static_cast<int>(a500::NetworkCardId::PiStormRpiWifi);
          g_cfg.audio_card = 136;
          g_cfg.scsi_card = 229;
          std::string sd_img = resolve_asset("disks/pistorm_rpi3aplus_sdcard.img");
          if (sd_img.empty()) sd_img = (exe_dir() / "disks" / "pistorm_rpi3aplus_sdcard.img").string();
          if (!std::filesystem::exists(widen(sd_img))) {
            a500::create_pistorm_rpi_sdcard_img(sd_img);
          }
        }
        save_roms();
        check_ram_menu();
        check_video_menu();
        rebuild();
        trigger_video_input_osd();
        a500::expwin::refresh_window();
      } else if (id == kIdPiStormInsertAdf0) {
        do_insert_adf(0, resolve_asset("drivers/pistorm_emu68_install.adf"), true);
      } else if (id == kIdPiStormMountTools) {
        do_insert_adf(1, resolve_asset("drivers/net_pistorm_wifi_install.adf"), true);
        std::string tools_zip = resolve_asset("drivers/Emu68-tools-v1.1.zip");
        if (!tools_zip.empty()) {
          ShellExecuteW(hwnd, L"open", widen(tools_zip).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
      } else if (id == kIdPiStormOpenSd) {
        std::string sd_img = resolve_asset("disks/pistorm_rpi3aplus_sdcard.img");
        if (sd_img.empty()) sd_img = (exe_dir() / "disks" / "pistorm_rpi3aplus_sdcard.img").string();
        if (!std::filesystem::exists(widen(sd_img))) {
          a500::create_pistorm_rpi_sdcard_img(sd_img);
        }
        std::string sd_dir = resolve_asset("pistorm_sdcard");
        if (sd_dir.empty()) sd_dir = (exe_dir() / "pistorm_sdcard").string();
        ShellExecuteW(hwnd, L"open", widen(sd_dir).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      } else if (id == kIdPiStormPdfMan) {
        open_manual_in_host_viewer(hwnd, "manuals/PiStorm_Emu68_RPi3APlus_Manual.pdf");
      } else if (id == kIdPiStormTxtMan) {
        open_manual_in_host_viewer(hwnd, "manuals/pistorm_emu68_manual.txt");
      } else if (id == kIdCoffinMountAdf0) {
        do_insert_adf(0, resolve_asset("drivers/coffin_os_vampire_install.adf", "disks/CoffinOS_R65_Vampire_Install.adf"), true);
      } else if (id == kIdCoffinAttachHd) {
        std::string coffin_hd = resolve_asset("disks/a1200hd_vampire.hdf", "disks/coffin_os_vampire.hdf");
        if (!coffin_hd.empty()) {
          g_cfg.hdf = coffin_hd;
          save_roms();
          check_ram_menu();
          rebuild();
          a500::expwin::refresh_window();
        }
      } else if (id >= kIdMiscExpNone && id <= kIdMiscExpLast) {
        g_cfg.misc_expansion_card = id - kIdMiscExpNone;
        save_roms();
        check_ram_menu();
        rebuild();
        a500::expwin::refresh_window();
      } else if (id == kIdMiscExpDrv0 || id == kIdMiscExpDrv1) {
        if (const auto* xinf = a500::MiscExpansionCard::card_info(g_cfg.misc_expansion_card)) {
          if (xinf->driver_adf && xinf->driver_adf[0] != '\0') {
            do_insert_adf((id == kIdMiscExpDrv0) ? 0 : 1, resolve_asset(xinf->driver_adf), false);
          }
        }
      } else if (id == kIdMiscExpPkg) {
        if (const auto* xinf = a500::MiscExpansionCard::card_info(g_cfg.misc_expansion_card)) {
          if (xinf->install_pkg && xinf->install_pkg[0] != '\0') {
            std::string pkg_path = resolve_asset(xinf->install_pkg);
            std::string ext = std::filesystem::path(widen(pkg_path)).extension().string();
            for (char& ch : ext) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (ext == ".adf" || ext == ".dms" || ext == ".lha" || ext == ".lzh") {
              do_insert_adf(0, pkg_path, false);
            } else {
              if (xinf->driver_adf && xinf->driver_adf[0] != '\0') {
                do_insert_adf(0, resolve_asset(xinf->driver_adf), false);
              }
              ShellExecuteW(hwnd, L"open", widen(pkg_path).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
          }
        }
      } else if (id == kIdMiscExpMan) {
        if (const auto* xinf = a500::MiscExpansionCard::card_info(g_cfg.misc_expansion_card)) {
          if (xinf->manual_txt && xinf->manual_txt[0] != '\0') {
            open_manual_in_host_viewer(hwnd, xinf->manual_txt);
          }
        }
      } else if (id == kIdMiscExpPdf) {
        if (const auto* xinf = a500::MiscExpansionCard::card_info(g_cfg.misc_expansion_card)) {
          if (xinf->manual_pdf && xinf->manual_pdf[0] != '\0') {
            open_manual_in_host_viewer(hwnd, xinf->manual_pdf);
          }
        }
      } else if (id == kIdMiscExpFreeze) {
        if (g_mac && g_mac->misc_exp().is_freezer()) {
          g_mac->misc_exp().trigger_freeze();
        }
      } else if (id >= kIdMiscExpSmartGain0 && id <= kIdMiscExpSmartGain2) {
        if (g_mac) {
          g_mac->misc_exp().set_smartport_gain(static_cast<uint8_t>(id - kIdMiscExpSmartGain0));
          a500::expwin::refresh_window();
        }
      } else if (id == kIdMiscExpSmartDualTrig) {
        if (g_mac) {
          g_mac->misc_exp().set_smartport_dual_trigger(!g_mac->misc_exp().smartport_dual_trigger());
          a500::expwin::refresh_window();
        }
      } else if (id >= kIdMiscExpSmartMouse0 && id <= kIdMiscExpSmartMouse2) {
        if (g_mac) {
          g_mac->misc_exp().set_smartport_mouse_mode(static_cast<uint8_t>(id - kIdMiscExpSmartMouse0));
          a500::expwin::refresh_window();
        }
      } else if (id == kIdMiscExpSmartCenterTrim) {
        if (g_mac) {
          g_mac->misc_exp().set_smartport_trim(0, 0, 0);
          g_mac->misc_exp().set_smartport_trim(1, 0, 0);
          a500::expwin::refresh_window();
        }
      } else if (id >= kIdSysBoardNone && id <= kIdSysBoardLast) {
        g_cfg.system_board_card = id - kIdSysBoardNone;
        save_roms();
        check_ram_menu();
        rebuild();
        a500::expwin::refresh_window();
      } else if (id == kIdSysBoardCoin1 || id == kIdSysBoardCoin2) {
        if (g_mac && g_mac->sys_board().enabled()) {
          g_mac->sys_board().insert_coin((id == kIdSysBoardCoin1) ? 0 : 1);
        }
      } else if (id == kIdSysBoardStart1 || id == kIdSysBoardStart2) {
        if (g_mac && g_mac->sys_board().enabled()) {
          int p = (id == kIdSysBoardStart1) ? 0 : 1;
          g_mac->sys_board().set_start_button(p, !g_mac->sys_board().start_button(p));
        }
      } else if (id == kIdSysBoardService) {
        if (g_mac && g_mac->sys_board().enabled()) {
          g_mac->sys_board().set_service_switch(!g_mac->sys_board().service_switch());
        }
      } else if (id == kIdSysBoardNextSlot) {
        if (g_mac && g_mac->sys_board().enabled()) {
          int next_s = (g_mac->sys_board().game_slot() + 1) % 10;
          g_mac->sys_board().set_game_slot(next_s);
          a500::expwin::refresh_window();
        }
      } else if (id == kIdSysBoardBrowseRom) {
        std::string p = open_file(hwnd, L"Amiga Arcade / System ROM (*.rom;*.bin;*.u1)\0*.rom;*.bin;*.u1\0All files\0*.*\0");
        if (!p.empty()) {
          g_cfg.system_board_rom = p;
          save_roms();
          rebuild();
          a500::expwin::refresh_window();
        }
      } else if (id == kIdSysBoardDefRom) {
        g_cfg.system_board_rom.clear();
        save_roms();
        rebuild();
        a500::expwin::refresh_window();
      } else if (id == kIdSysBoardDrv0 || id == kIdSysBoardDrv1) {
        if (const auto* sinf = a500::AmigaSystemBoard::card_info(g_cfg.system_board_card)) {
          if (sinf->driver_adf && sinf->driver_adf[0] != '\0') {
            do_insert_adf((id == kIdSysBoardDrv0) ? 0 : 1, resolve_asset(sinf->driver_adf), false);
          }
        }
      } else if (id == kIdSysBoardMan) {
        if (const auto* sinf = a500::AmigaSystemBoard::card_info(g_cfg.system_board_card)) {
          if (sinf->manual_txt && sinf->manual_txt[0] != '\0') {
            open_manual_in_host_viewer(hwnd, sinf->manual_txt);
          }
        }
      } else if (id == kIdSysBoardPdf) {
        if (const auto* sinf = a500::AmigaSystemBoard::card_info(g_cfg.system_board_card)) {
          if (sinf->manual_pdf && sinf->manual_pdf[0] != '\0') {
            open_manual_in_host_viewer(hwnd, sinf->manual_pdf);
          }
        }
      } else if (id == kIdSysBoardZip) {
        if (const auto* sinf = a500::AmigaSystemBoard::card_info(g_cfg.system_board_card)) {
          if (sinf->manual_zip && sinf->manual_zip[0] != '\0') {
            std::string zip_p = resolve_asset(sinf->manual_zip);
            if (!zip_p.empty()) {
              ShellExecuteW(hwnd, L"open", widen(zip_p).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
          }
        }
      } else if (id >= kIdBusboardNone && id <= kIdBusboardLast) {
        int bid = id - kIdBusboardNone;
        g_cfg.busboard_card = bid;
        if (g_cfg.a1200) {
          g_cfg.micronik_z3i = (bid == 1);
        }
        if (bid == 0) {
          g_cfg.pci_gpu_card = 0;
          g_cfg.pci_sound_card = 0;
          g_cfg.pci_net_card = 0;
          g_cfg.pci_usb_card = 0;
        }
        save_roms();
        check_ram_menu();
        rebuild();
        a500::expwin::refresh_window();
      } else if (id == kIdBusboardDrv0 || id == kIdBusboardDrv1 || id == kIdBusboardPkg) {
        int bid = (g_cfg.busboard_card > 0) ? g_cfg.busboard_card : ((g_cfg.a1200 && g_cfg.micronik_z3i) ? 1 : 0);
        if (const auto* binf = a500::PciBusBoard::card_info(bid)) {
          if (binf->driver_adf && binf->driver_adf[0] != '\0') {
            do_insert_adf((id == kIdBusboardDrv1) ? 1 : 0, resolve_asset(binf->driver_adf), false);
          }
        }
      } else if (id == kIdBusboardMan) {
        int bid = (g_cfg.busboard_card > 0) ? g_cfg.busboard_card : ((g_cfg.a1200 && g_cfg.micronik_z3i) ? 1 : 0);
        if (const auto* binf = a500::PciBusBoard::card_info(bid)) {
          if (binf->manual_txt && binf->manual_txt[0] != '\0') {
            open_manual_in_host_viewer(hwnd, binf->manual_txt);
          }
        }
      } else if (id == kIdBusboardPdf) {
        int bid = (g_cfg.busboard_card > 0) ? g_cfg.busboard_card : ((g_cfg.a1200 && g_cfg.micronik_z3i) ? 1 : 0);
        if (const auto* binf = a500::PciBusBoard::card_info(bid)) {
          if (binf->manual_pdf && binf->manual_pdf[0] != '\0') {
            open_manual_in_host_viewer(hwnd, binf->manual_pdf);
          }
        }
      } else if (id >= kIdPciGpuNone && id <= kIdPciGpuLast) {
        g_cfg.pci_gpu_card = id - kIdPciGpuNone;
        if (g_cfg.pci_gpu_card > 0) {
          if (g_cfg.pci_gpu_card == 4) g_cfg.rtg_card = static_cast<int>(a500::RtgCardId::Phase5CyberVision64_3d);
          else if (g_cfg.pci_gpu_card == 5) g_cfg.rtg_card = static_cast<int>(a500::RtgCardId::Phase5CyberVisionPpc);
          else if (g_cfg.pci_gpu_card == 6) g_cfg.rtg_card = static_cast<int>(a500::RtgCardId::VoodooBansheePci);
          else if (g_cfg.pci_gpu_card == 7) g_cfg.rtg_card = static_cast<int>(a500::RtgCardId::Voodoo3_2000Pci);
          else if (g_cfg.pci_gpu_card == 8) g_cfg.rtg_card = static_cast<int>(a500::RtgCardId::Voodoo4_4500Pci);
          else if (g_cfg.pci_gpu_card == 9 || g_cfg.pci_gpu_card == 2) g_cfg.rtg_card = static_cast<int>(a500::RtgCardId::Voodoo5_5500Pci);
          else g_cfg.rtg_card = static_cast<int>(a500::RtgCardId::MatayPrometheusVoodoo3);
          g_cfg.rtg_vram_mb = 0;  // Use selected PCI GPU's default VRAM (16 MB / 32 MB / 64 MB)
        }
        save_roms();
        check_ram_menu();
        rebuild();
        a500::expwin::refresh_window();
      } else if (id >= kIdPciSndNone && id <= kIdPciSndLast) {
        g_cfg.pci_sound_card = id - kIdPciSndNone;
        if (g_cfg.pci_sound_card > 0 && g_cfg.audio_card == 0) g_cfg.audio_card = 11;
        save_roms();
        check_ram_menu();
        rebuild();
        a500::expwin::refresh_window();
      } else if (id >= kIdPciNetNone && id <= kIdPciNetLast) {
        g_cfg.pci_net_card = id - kIdPciNetNone;
        if (g_cfg.pci_net_card > 0 && g_cfg.net_card == 0) {
          g_cfg.net_card = static_cast<int>(a500::NetworkCardId::ICompXSurf);
        }
        save_roms();
        check_ram_menu();
        rebuild();
        a500::expwin::refresh_window();
      } else if (id >= kIdPciUsbNone && id <= kIdPciUsbLast) {
        g_cfg.pci_usb_card = id - kIdPciUsbNone;
        if (g_cfg.pci_usb_card == 1 && g_cfg.usb_io_card == 0) g_cfg.usb_io_card = 6;
        save_roms();
        check_ram_menu();
        rebuild();
        a500::expwin::refresh_window();
      } else if (id >= kIdSecExpBase && id <= kIdSecExpLast) {
        uint32_t bit = 1u << static_cast<uint32_t>(id - kIdSecExpBase);
        g_cfg.secondary_exp_flags ^= bit;
        const bool on = (g_cfg.secondary_exp_flags & bit) != 0;
        if (bit == 0x04u) {
          g_cfg.cybervision_ppc = on;
        } else if (bit == 0x08u && on && g_cfg.rtg_card == static_cast<int>(a500::RtgCardId::VillageTronicPicasso4)) {
          g_cfg.audio_card = 134;
        } else if (bit == 0x10u) {
          g_cfg.audio_card = on ? 135 : 0;
        } else if (bit == 0x20u && on && g_cfg.usb_io_card == 0) {
          g_cfg.usb_io_card = 5;
        }
        save_roms();
        check_ram_menu();
        rebuild();
        a500::expwin::refresh_window();
      } else if (id >= kIdChipsetPresetAuto && id <= kIdChipsetPresetSaga) {
        switch (id) {
          case kIdChipsetPresetAuto:
            g_cfg.agnus_model = 0;
            g_cfg.denise_model = 0;
            g_cfg.paula_model = 0;
            g_cfg.gary_model = 0;
            g_cfg.ramsey_model = 0;
            g_cfg.dmac_model = 0;
            g_cfg.buster_model = 0;
            break;
          case kIdChipsetPresetA1000Early:
            g_cfg.agnus_model = 1;   // MOS 8361 Thin Agnus NTSC 512KB
            g_cfg.denise_model = 1;  // MOS 8362R5 Early Denise (No-EHB)
            g_cfg.paula_model = 1;   // MOS 8364R4 Early Paula
            g_cfg.gary_model = 0;
            break;
          case kIdChipsetPresetOcsPal:
            g_cfg.agnus_model = 4;   // MOS 8371 Fat Agnus PAL 512KB
            g_cfg.denise_model = 2;  // MOS 8362R8 OCS Denise (EHB)
            g_cfg.paula_model = 2;   // MOS 8364R7 OCS/ECS Paula
            g_cfg.gary_model = 1;    // MOS 5719 Standard Gary
            break;
          case kIdChipsetPresetOcsNtsc:
            g_cfg.agnus_model = 3;   // MOS 8370 Fat Agnus NTSC 512KB
            g_cfg.denise_model = 2;  // MOS 8362R8 OCS Denise (EHB)
            g_cfg.paula_model = 2;   // MOS 8364R7 OCS/ECS Paula
            g_cfg.gary_model = 1;    // MOS 5719 Standard Gary
            break;
          case kIdChipsetPresetEcs1M:
            g_cfg.agnus_model = g_cfg.ntsc ? 6 : 5;  // MOS 8372A ECS 1MB
            g_cfg.denise_model = 3;  // MOS 8373R3 ECS Super Denise
            g_cfg.paula_model = 2;   // MOS 8364R7 OCS/ECS Paula
            g_cfg.gary_model = 1;    // MOS 5719 Standard Gary
            break;
          case kIdChipsetPresetEcs2M:
            g_cfg.agnus_model = g_cfg.ntsc ? 9 : 8;  // CSG 8375 ECS 2MB Super Agnus
            g_cfg.denise_model = 4;  // CSG 8373R4 ECS Super Denise
            g_cfg.paula_model = 2;   // MOS 8364R7 OCS/ECS Paula
            break;
          case kIdChipsetPresetAga:
            g_cfg.agnus_model = g_cfg.ntsc ? 11 : 10; // CSG 8374 Alice 2MB AGA
            g_cfg.denise_model = 5;  // CSG 4203 Lisa 24-bit AGA
            g_cfg.paula_model = 3;   // CSG 8364R7 PLCC AGA Paula
            break;
          case kIdChipsetPresetSaga:
            g_cfg.agnus_model = g_cfg.ntsc ? 11 : 10;
            g_cfg.denise_model = 6;  // Apollo SAGA Isabel
            g_cfg.paula_model = 4;   // Apollo Arne 16-bit 8-Ch Audio
            break;
          default:
            break;
        }
        if (g_mac) g_mac->apply_chipset_models();
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdAgnusBase && id <= kIdAgnusLast) {
        g_cfg.agnus_model = id - kIdAgnusBase;
        if (g_mac) g_mac->apply_chipset_models();
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdDeniseBase && id <= kIdDeniseLast) {
        g_cfg.denise_model = id - kIdDeniseBase;
        if (g_mac) g_mac->apply_chipset_models();
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdPaulaBase && id <= kIdPaulaLast) {
        g_cfg.paula_model = id - kIdPaulaBase;
        if (g_mac) g_mac->apply_chipset_models();
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdGaryBase && id <= kIdGaryLast) {
        g_cfg.gary_model = id - kIdGaryBase;
        if (g_mac) g_mac->apply_chipset_models();
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdRamseyBase && id <= kIdRamseyLast) {
        g_cfg.ramsey_model = id - kIdRamseyBase;
        if (g_mac) g_mac->apply_chipset_models();
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdDmacBase && id <= kIdDmacLast) {
        g_cfg.dmac_model = id - kIdDmacBase;
        if (g_mac) g_mac->apply_chipset_models();
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id >= kIdBusterBase && id <= kIdBusterLast) {
        g_cfg.buster_model = id - kIdBusterBase;
        if (g_mac) g_mac->apply_chipset_models();
        save_roms();
        check_ram_menu();
        rebuild();
      } else if (id == kIdChipsetInspector || id == kIdOpenAsmIde || id == kIdEnterDebugger) {
        a500::asmide::IdeCallbacks icb;
        icb.get_machine = []() -> a500::Machine* { return g_mac.get(); };
        icb.is_paused = []() -> bool { return g_paused; };
        icb.set_paused = [hwnd](bool p) {
          g_paused = p;
          if (!p && g_startup_screen) {
            g_startup_screen = false;
            g_startup_btn_hover = false;
            QueryPerformanceCounter(&g_qpc_last);
            g_frame_accum = 0.0;
          }
          CheckMenuItem(g_menu, kIdPause, MF_BYCOMMAND | (g_paused ? MF_CHECKED : MF_UNCHECKED));
          if (hwnd) {
            InvalidateRect(hwnd, nullptr, FALSE);
            UpdateWindow(hwnd);
          }
        };
        icb.refresh_main_window = [hwnd]() {
          if (g_startup_screen && g_mac && g_mac->cpu().cycles > 0) {
            g_startup_screen = false;
            g_startup_btn_hover = false;
            QueryPerformanceCounter(&g_qpc_last);
            g_frame_accum = 0.0;
          }
          if (g_mac && !g_mac->audio().empty()) {
            g_audio.submit(g_mac->audio_stereo(), g_mac->audio_sample_rate());
          }
          if (hwnd) {
            InvalidateRect(hwnd, nullptr, FALSE);
            UpdateWindow(hwnd);
          }
          sync_disks_window();
        };
        icb.mount_adf_in_drive = [](int unit, const std::string& path) {
          do_insert_adf(unit, path, false);
        };
        if (id == kIdChipsetInspector) {
          a500::asmide::sysmon::open_system_monitor_window(hwnd, icb);
        } else {
          a500::asmide::open_asm_ide_window(hwnd, icb, id == kIdEnterDebugger);
        }
      } else if (id == kIdOpenDeveloperFolder) {
        std::string dev_p = resolve_asset("developer");
        if (dev_p.empty()) dev_p = (exe_dir() / "developer").string();
        ShellExecuteW(hwnd, L"open", widen(dev_p).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      } else if (id >= kIdMountNdkBase && id <= kIdMountNdkBase + 4) {
        static const char* kNdkAdfPaths[5] = {
            "developer/sdk/ndk_1.2_1.3/AmigaOS_NDK_1.3_SDK.adf",
            "developer/sdk/ndk_2.04_2.1/AmigaOS_NDK_2.04_SDK.adf",
            "developer/sdk/ndk_3.0/AmigaOS_NDK_3.0_SDK.adf",
            "developer/sdk/ndk_3.1/AmigaOS_NDK_3.1_SDK.adf",
            "developer/sdk/ndk_3.5_3.9/AmigaOS_NDK_3.9_SDK.adf",
        };
        std::string adf = resolve_asset(kNdkAdfPaths[id - kIdMountNdkBase]);
        if (!adf.empty()) do_insert_adf(0, adf, false);
      }
      return 0;
    }
    case WM_GETMINMAXINFO: {
      auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
      const int bar = g_status_bar ? 34 : 0;
      int nc_w = 16;
      int nc_h = 58;
      if (hwnd && IsWindow(hwnd)) {
        RECT wr{}, cr{};
        if (GetWindowRect(hwnd, &wr) && GetClientRect(hwnd, &cr) && cr.right > 0) {
          nc_w = (wr.right - wr.left) - cr.right;
          nc_h = (wr.bottom - wr.top) - cr.bottom;
        } else {
          RECT adj{0, 0, 400, 300 + bar};
          AdjustWindowRect(&adj, WS_OVERLAPPEDWINDOW, TRUE);
          nc_w = (adj.right - adj.left) - 400;
          nc_h = (adj.bottom - adj.top) - (300 + bar);
        }
      }
      mmi->ptMinTrackSize.x = 400 + nc_w;
      mmi->ptMinTrackSize.y = 300 + bar + nc_h;
      return 0;
    }
    case WM_SIZING: {
      auto* r = reinterpret_cast<RECT*>(lp);
      RECT wr{}, cr{};
      GetWindowRect(hwnd, &wr);
      GetClientRect(hwnd, &cr);
      const int bar = g_status_bar ? 34 : 0;
      const int nc_w = (wr.right - wr.left) - cr.right;
      const int nc_h = (wr.bottom - wr.top) - cr.bottom;
      const int prop_vw = std::max(400, static_cast<int>(r->right - r->left) - nc_w);
      const int prop_vh = std::max(300, static_cast<int>(r->bottom - r->top) - nc_h - bar);
      int k = (wp == WMSZ_TOP || wp == WMSZ_BOTTOM) ? ((prop_vh + 1) / 3) : ((prop_vw + 2) / 4);
      if (k < 100) k = 100;

      RECT work{};
      HMONITOR mon = MonitorFromRect(r, MONITOR_DEFAULTTONEAREST);
      MONITORINFO mi{sizeof(mi)};
      if (mon && GetMonitorInfoW(mon, &mi)) {
        work = mi.rcWork;
      } else {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
      }
      const int max_vw = std::max(400, static_cast<int>(work.right - work.left) - nc_w);
      const int max_vh = std::max(300, static_cast<int>(work.bottom - work.top) - nc_h - bar);
      const int max_k = std::max(100, std::min(max_vw / 4, max_vh / 3));
      if (k > max_k) k = max_k;

      const int new_w = k * 4 + nc_w;
      const int new_h = k * 3 + bar + nc_h;
      const bool anchor_right = (wp == WMSZ_LEFT || wp == WMSZ_TOPLEFT || wp == WMSZ_BOTTOMLEFT);
      const bool anchor_bottom = (wp == WMSZ_TOP || wp == WMSZ_TOPLEFT || wp == WMSZ_TOPRIGHT);
      if (anchor_right) r->left = r->right - new_w;
      else r->right = r->left + new_w;
      if (anchor_bottom) r->top = r->bottom - new_h;
      else r->bottom = r->top + new_h;
      return TRUE;
    }
    case WM_EXITSIZEMOVE: {
      if (!IsZoomed(hwnd) && !IsIconic(hwnd)) {
        RECT cr{};
        GetClientRect(hwnd, &cr);
        const int bar = g_status_bar ? 34 : 0;
        const int vw = cr.right;
        const int vh = cr.bottom - bar;
        if (vw > 0 && vw * 3 != vh * 4) {
          const int k = std::max(100, (vw + 2) / 4);
          apply_view_resolution(hwnd, k * 4, k * 3);
        } else {
          sync_view_res_menu(hwnd);
          InvalidateRect(hwnd, nullptr, FALSE);
        }
      }
      return 0;
    }
    case WM_SETCURSOR:
      if (LOWORD(lp) == HTCLIENT) {
        if (g_mouse_captured) {
          SetCursor(nullptr);
          return TRUE;
        }
        POINT pt{};
        RECT cr{};
        if (GetCursorPos(&pt) && ScreenToClient(hwnd, &pt) && GetClientRect(hwnd, &cr)) {
          DisplayGeom g = compute_display_geom(cr.right, cr.bottom);
          if (g_startup_screen) {
            POINT cpt{pt.x - g.screen_client.left, pt.y - g.screen_client.top};
            if (PtInRect(&g_startup_btn_crt_rc, cpt)) {
              SetCursor(LoadCursor(nullptr, IDC_HAND));
              return TRUE;
            }
          }
          if (g_video.bezel) {
            int bx = pt.x - g.dst_x;
            int by = pt.y - g.dst_y;
            if (bezel_hit(g.bezel.flap, bx, by) || bezel_hit(g.bezel.badge, bx, by) ||
                bezel_hit(g.bezel.input_btn, bx, by) ||
                bezel_hit(g.bezel.power_btn, bx, by) || bezel_hit(g.bezel.power_led, bx, by)) {
              SetCursor(LoadCursor(nullptr, IDC_HAND));
              return TRUE;
            }
          }
        }
      }
      return DefWindowProcW(hwnd, msg, wp, lp);
    case WM_ACTIVATE:
      if (LOWORD(wp) == WA_INACTIVE) {
        release_mouse();
        return 0;
      }
      return DefWindowProcW(hwnd, msg, wp, lp);
    case WM_ENTERMENULOOP:
    case WM_ENTERSIZEMOVE:
      release_mouse();
      return DefWindowProcW(hwnd, msg, wp, lp);
    case WM_MOVE:
    case WM_SIZE:
      if (g_mouse_captured) {
        RECT sr{};
        if (msg == WM_SIZE && wp == SIZE_MINIMIZED) {
          release_mouse();
        } else if (compute_capture_screen_rect(hwnd, sr)) {
          ClipCursor(&sr);
          recenter_captured_cursor(hwnd);
        } else {
          release_mouse();
        }
      }
      if (msg == WM_SIZE && wp != SIZE_MINIMIZED) {
        sync_view_res_menu(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
      }
      return DefWindowProcW(hwnd, msg, wp, lp);
    case WM_KILLFOCUS:
      release_mouse();
      return 0;
    case WM_KEYDOWN:
    case WM_KEYUP:
    case WM_SYSKEYDOWN:
    case WM_SYSKEYUP: {
      bool is_up = (msg == WM_KEYUP || msg == WM_SYSKEYUP);
      if (!is_up && msg == WM_SYSKEYDOWN && wp == VK_F4) {
        return DefWindowProcW(hwnd, msg, wp, lp);
      }
      bool is_shift_vk = (wp == VK_SHIFT || wp == VK_LSHIFT || wp == VK_RSHIFT);
      bool is_ctrl_vk = (wp == VK_CONTROL || wp == VK_LCONTROL || wp == VK_RCONTROL);
      if (!is_up && g_mouse_captured && (is_shift_vk || is_ctrl_vk)) {
        bool shift = is_shift_vk || g_key_down[0x60] || g_key_down[0x61] ||
                     (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        bool ctrl = is_ctrl_vk || g_key_down[0x63] ||
                    (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (shift && ctrl) {
          release_mouse();
          return 0;
        }
      }
      if (!is_up && g_startup_screen && (wp == VK_RETURN || wp == VK_SPACE)) {
        g_startup_screen = false;
        g_startup_btn_hover = false;
        QueryPerformanceCounter(&g_qpc_last);
        g_frame_accum = 0.0;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
      }
      if (g_mac && g_mac->sam460_active() && !g_startup_screen) {
        if (!is_up) {
          g_mac->sam460().on_key_down(static_cast<int>(wp));
          InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
      }
      if (g_mac && g_mac->pegasos2_active() && !g_startup_screen) {
        if (!is_up) {
          g_mac->pegasos2().on_key_down(static_cast<int>(wp));
          InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
      }
      if (g_mac && g_mac->showing_rpi_direct() && !g_startup_screen) {
        if (!is_up) {
          auto act = g_mac->rpi_direct().on_key_down(static_cast<int>(wp));
          handle_rpi_host_action(hwnd, act);
          InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
      }
      if (g_mac && g_mac->showing_pc_bridge() && !g_startup_screen) {
        if (!is_up) {
          if (wp == VK_RETURN) {
            g_mac->bridge().send_key('\r');
            InvalidateRect(hwnd, nullptr, FALSE);
          } else if (wp == VK_BACK) {
            g_mac->bridge().send_key('\b');
            InvalidateRect(hwnd, nullptr, FALSE);
          }
        }
        return 0;
      }
      if (g_mac) {
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        bool lalt = (GetKeyState(VK_LMENU) & 0x8000) != 0 || (GetKeyState(VK_F11) & 0x8000) != 0;
        bool ralt = (GetKeyState(VK_RMENU) & 0x8000) != 0 || (GetKeyState(VK_F12) & 0x8000) != 0;
        if (!is_up && ctrl && lalt && ralt) {
          rebuild();  // Ctrl-Amiga-Amiga
          return 0;
        }
        auto keys = [&](int port, int up, int down, int left, int right, int fire) {
          if (g_mac->port_device(port) != 2) return;
          int x = 0, y = 0;
          bool f = (GetAsyncKeyState(fire) & 0x8000) != 0;
          if (GetAsyncKeyState(left) & 0x8000) x = -1;
          if (GetAsyncKeyState(right) & 0x8000) x = 1;
          if (GetAsyncKeyState(up) & 0x8000) y = -1;
          if (GetAsyncKeyState(down) & 0x8000) y = 1;
          g_mac->set_port_digital(port, x, y, f);
        };
        keys(0, 'W', 'S', 'A', 'D', VK_LSHIFT);
        keys(1, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, VK_RCONTROL);
        // Caps Lock on Amiga is a mechanical toggle: send 0x62 when locked ON, 0xE2 when unlocked OFF.
        if (wp == VK_CAPITAL) {
          if (!is_up && (lp & 0x40000000) == 0) {
            bool caps_on = (GetKeyState(VK_CAPITAL) & 1) != 0;
            g_mac->queue_key(static_cast<uint8_t>(caps_on ? 0x62 : 0xE2));
          }
          return 0;
        }
        // Suppress Windows key-repeat make events; AmigaOS input.device handles repeat timing natively.
        if (!is_up && (lp & 0x40000000) != 0) return 0;
        int raw = raw_key(wp, lp, is_up);
        if (raw >= 0) {
          int base = raw & 0x7F;
          if (!is_up) {
            g_key_down[base] = true;
            g_mac->queue_key(static_cast<uint8_t>(raw));
          } else if (g_key_down[base]) {
            g_key_down[base] = false;
            g_mac->queue_key(static_cast<uint8_t>(raw));
          }
        }
      }
      return 0;
    }
    case WM_CHAR: {
      if (g_mac && g_mac->sam460_active() && !g_startup_screen) {
        if (wp >= 32 && wp < 127) {
          g_mac->sam460().on_char(static_cast<char>(wp));
          InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
      }
      if (g_mac && g_mac->pegasos2_active() && !g_startup_screen) {
        if (wp >= 32 && wp < 127) {
          g_mac->pegasos2().on_char(static_cast<char>(wp));
          InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
      }
      if (g_mac && g_mac->showing_rpi_direct() && !g_startup_screen) {
        if (wp >= 32 && wp < 127) {
          auto act = g_mac->rpi_direct().on_char(static_cast<char>(wp));
          handle_rpi_host_action(hwnd, act);
          InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
      }
      if (g_mac && g_mac->showing_pc_bridge() && !g_startup_screen) {
        if (wp >= 32 && wp < 127) {
          g_mac->bridge().send_key(static_cast<char>(wp));
          InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
      }
      return 0;
    }
    case WM_POINTERDOWN:
    case WM_POINTERUPDATE:
    case WM_POINTERUP:
    case WM_POINTERENTER:
    case WM_POINTERLEAVE: {
      UINT32 ptr_id = GET_POINTERID_WPARAM(wp);
      POINTER_PEN_INFO pen_info{};
      if (GetPointerPenInfo(ptr_id, &pen_info)) {
        g_host_pen_active = true;
        if (g_mac) {
          POINT pt = pen_info.pointerInfo.ptPixelLocation;
          ScreenToClient(hwnd, &pt);
          RECT cr{};
          GetClientRect(hwnd, &cr);
          DisplayGeom dg = compute_display_geom(cr.right, cr.bottom);
          int sw = std::max<int>(1, dg.screen_client.right - dg.screen_client.left);
          int sh = std::max<int>(1, dg.screen_client.bottom - dg.screen_client.top);
          float nx = std::clamp(static_cast<float>(pt.x - dg.screen_client.left) / static_cast<float>(sw), 0.0f, 1.0f);
          float ny = std::clamp(static_cast<float>(pt.y - dg.screen_client.top) / static_cast<float>(sh), 0.0f, 1.0f);
          float press = std::clamp(static_cast<float>(pen_info.pressure) / 1024.0f, 0.0f, 1.0f);
          uint8_t btns = 0;
          if ((pen_info.pointerInfo.pointerFlags & POINTER_FLAG_FIRSTBUTTON) || press > 0.02f) btns |= 0x01u;
          if ((pen_info.pointerInfo.pointerFlags & POINTER_FLAG_SECONDBUTTON) || (pen_info.penFlags & PEN_FLAG_BARREL)) btns |= 0x02u;
          if (pen_info.penFlags & PEN_FLAG_ERASER) btns |= 0x04u;
          bool in_prox = (msg != WM_POINTERLEAVE);
          g_mac->set_graphics_tablet_state(true, nx, ny, press, btns, in_prox);
        }
        return 0;
      }
      return DefWindowProcW(hwnd, msg, wp, lp);
    }
    case WM_MOUSEWHEEL: {
      // To the Amiga as the keys $7A (up) and $7B (down), like a NewMouse driver. C:NyxPatch makes them scroll.
      static int turned = 0;
      if (!g_mac || g_startup_screen || g_mac->sam460_active() || g_mac->pegasos2_active() || g_mac->showing_rpi_direct() ||
          g_mac->showing_pc_bridge()) {
        return DefWindowProcW(hwnd, msg, wp, lp);
      }
      turned += static_cast<short>(HIWORD(wp));
      for (int n = 0; std::abs(turned) >= WHEEL_DELTA; ++n) {
        if (n < 8) g_mac->queue_key(turned > 0 ? 0x7A : 0x7B);
        turned -= turned > 0 ? WHEEL_DELTA : -WHEEL_DELTA;
      }
      return 0;
    }
    case WM_MOUSEMOVE: {
      if (!g_mouse_captured) {
        if (g_mac && g_mac->sam460_active() && !g_startup_screen) {
          int x = static_cast<short>(LOWORD(lp));
          int y = static_cast<short>(HIWORD(lp));
          RECT cr{};
          GetClientRect(hwnd, &cr);
          DisplayGeom g = compute_display_geom(cr.right, cr.bottom);
          int sw = std::max<int>(1, g.screen_client.right - g.screen_client.left);
          int sh = std::max<int>(1, g.screen_client.bottom - g.screen_client.top);
          if (x >= g.screen_client.left && x < g.screen_client.right &&
              y >= g.screen_client.top && y < g.screen_client.bottom) {
            int px = (x - g.screen_client.left) * g_mac->sam460().fb_width() / sw;
            int py = (y - g.screen_client.top) * g_mac->sam460().fb_height() / sh;
            g_mac->sam460().on_mouse_move(px, py);
            InvalidateRect(hwnd, nullptr, FALSE);
          }
          return 0;
        }
        if (g_mac && g_mac->pegasos2_active() && !g_startup_screen) {
          int x = static_cast<short>(LOWORD(lp));
          int y = static_cast<short>(HIWORD(lp));
          RECT cr{};
          GetClientRect(hwnd, &cr);
          DisplayGeom g = compute_display_geom(cr.right, cr.bottom);
          int sw = std::max<int>(1, g.screen_client.right - g.screen_client.left);
          int sh = std::max<int>(1, g.screen_client.bottom - g.screen_client.top);
          if (x >= g.screen_client.left && x < g.screen_client.right &&
              y >= g.screen_client.top && y < g.screen_client.bottom) {
            int px = (x - g.screen_client.left) * g_mac->pegasos2().fb_width() / sw;
            int py = (y - g.screen_client.top) * g_mac->pegasos2().fb_height() / sh;
            g_mac->pegasos2().on_mouse_move(px, py);
            InvalidateRect(hwnd, nullptr, FALSE);
          }
          return 0;
        }
      if (g_mac && g_mac->showing_rpi_direct() && !g_startup_screen) {
          int x = static_cast<short>(LOWORD(lp));
          int y = static_cast<short>(HIWORD(lp));
          RECT cr{};
          GetClientRect(hwnd, &cr);
          DisplayGeom g = compute_display_geom(cr.right, cr.bottom);
          int sw = std::max<int>(1, g.screen_client.right - g.screen_client.left);
          int sh = std::max<int>(1, g.screen_client.bottom - g.screen_client.top);
          if (x >= g.screen_client.left && x < g.screen_client.right &&
              y >= g.screen_client.top && y < g.screen_client.bottom) {
            int rx = (x - g.screen_client.left) * a500::RpiDirectConsole::kWidth / sw;
            int ry = (y - g.screen_client.top) * a500::RpiDirectConsole::kHeight / sh;
            g_mac->rpi_direct().on_mouse_move(rx, ry);
            InvalidateRect(hwnd, nullptr, FALSE);
          }
          return 0;
        }
        if (g_startup_screen) {
          int x = static_cast<short>(LOWORD(lp));
          int y = static_cast<short>(HIWORD(lp));
          RECT cr{};
          GetClientRect(hwnd, &cr);
          DisplayGeom g = compute_display_geom(cr.right, cr.bottom);
          POINT cpt{x - g.screen_client.left, y - g.screen_client.top};
          bool hov = PtInRect(&g_startup_btn_crt_rc, cpt) != FALSE;
          if (hov != g_startup_btn_hover) {
            g_startup_btn_hover = hov;
            InvalidateRect(hwnd, nullptr, FALSE);
          }
        }
        return 0;
      }
      int x = static_cast<short>(LOWORD(lp));
      int y = static_cast<short>(HIWORD(lp));
      int dx = x - g_capture_cx;
      int dy = y - g_capture_cy;
      g_capture_cx = x;
      g_capture_cy = y;
      if (dx != 0 || dy != 0) {
        g_mouse_dx = std::clamp(g_mouse_dx + dx, -512, 512);
        g_mouse_dy = std::clamp(g_mouse_dy + dy, -512, 512);
        RECT cr{};
        GetClientRect(hwnd, &cr);
        DisplayGeom g = compute_display_geom(cr.right, cr.bottom);
        const int margin = 32;
        bool near_edge = (x < g.screen_client.left + margin || x >= g.screen_client.right - margin ||
                          y < g.screen_client.top + margin || y >= g.screen_client.bottom - margin);
        if (near_edge && (GetTickCount64() - g_last_recenter_ms) >= 20) {
          recenter_captured_cursor(hwnd);
        }
      }
      return 0;
    }
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN: {
      if (!g_mouse_captured) {
        int x = static_cast<short>(LOWORD(lp));
        int y = static_cast<short>(HIWORD(lp));
        RECT cr{};
        GetClientRect(hwnd, &cr);
        DisplayGeom g = compute_display_geom(cr.right, cr.bottom);
        if (msg == WM_LBUTTONDOWN && g_video.bezel) {
          int bx = x - g.dst_x;
          int by = y - g.dst_y;
          if (bezel_hit(g.bezel.power_btn, bx, by) || bezel_hit(g.bezel.power_led, bx, by)) {
            int act = a500::splash::show_1084_power_requester(hwnd);
            if (act == 1) {
              g_startup_screen = false;
              g_startup_btn_hover = false;
              rebuild();
              InvalidateRect(hwnd, nullptr, FALSE);
            } else if (act == 2) {
              PostQuitMessage(0);
            }
            return 0;
          }
          if (bezel_hit(g.bezel.input_btn, bx, by)) {
            if (g_mac) {
              g_mac->toggle_display_input();
              g_cfg.display_input_mode = g_mac->display_input_mode();
            } else {
              g_cfg.display_input_mode = (g_cfg.display_input_mode == 1) ? 2 : 1;
            }
            check_video_menu();
            save_roms();
            update_window_title();
            trigger_video_input_osd();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
          }
          if (bezel_hit(g.bezel.flap, bx, by) || bezel_hit(g.bezel.badge, bx, by)) {
            if (g_fx && IsWindowVisible(g_fx)) {
              ShowWindow(g_fx, SW_HIDE);
              InvalidateRect(hwnd, nullptr, FALSE);
            } else {
              open_effects(hwnd);
            }
            return 0;
          }
        }
        if (g_startup_screen) {
          if (msg == WM_LBUTTONDOWN) {
            POINT cpt{x - g.screen_client.left, y - g.screen_client.top};
            if (PtInRect(&g_startup_btn_crt_rc, cpt)) {
              g_startup_screen = false;
              g_startup_btn_hover = false;
              QueryPerformanceCounter(&g_qpc_last);
              g_frame_accum = 0.0;
              InvalidateRect(hwnd, nullptr, FALSE);
            }
          }
          return 0;
        }
        if (g_mac && g_mac->sam460_active()) {
          if (x >= g.screen_client.left && x < g.screen_client.right &&
              y >= g.screen_client.top && y < g.screen_client.bottom) {
            int sw = std::max<int>(1, g.screen_client.right - g.screen_client.left);
            int sh = std::max<int>(1, g.screen_client.bottom - g.screen_client.top);
            int px = (x - g.screen_client.left) * g_mac->sam460().fb_width() / sw;
            int py = (y - g.screen_client.top) * g_mac->sam460().fb_height() / sh;
            g_mac->sam460().on_mouse_click(px, py, msg == WM_LBUTTONDOWN);
            InvalidateRect(hwnd, nullptr, FALSE);
          }
          return 0;
        }
        if (g_mac && g_mac->pegasos2_active()) {
          if (x >= g.screen_client.left && x < g.screen_client.right &&
              y >= g.screen_client.top && y < g.screen_client.bottom) {
            int sw = std::max<int>(1, g.screen_client.right - g.screen_client.left);
            int sh = std::max<int>(1, g.screen_client.bottom - g.screen_client.top);
            int px = (x - g.screen_client.left) * g_mac->pegasos2().fb_width() / sw;
            int py = (y - g.screen_client.top) * g_mac->pegasos2().fb_height() / sh;
            g_mac->pegasos2().on_mouse_click(px, py, msg == WM_LBUTTONDOWN);
            InvalidateRect(hwnd, nullptr, FALSE);
          }
          return 0;
        }
        if (g_mac && g_mac->showing_rpi_direct()) {
          if (x >= g.screen_client.left && x < g.screen_client.right &&
              y >= g.screen_client.top && y < g.screen_client.bottom) {
            int sw = std::max<int>(1, g.screen_client.right - g.screen_client.left);
            int sh = std::max<int>(1, g.screen_client.bottom - g.screen_client.top);
            int rx = (x - g.screen_client.left) * a500::RpiDirectConsole::kWidth / sw;
            int ry = (y - g.screen_client.top) * a500::RpiDirectConsole::kHeight / sh;
            auto act = g_mac->rpi_direct().on_mouse_click(rx, ry, msg == WM_LBUTTONDOWN);
            handle_rpi_host_action(hwnd, act);
            InvalidateRect(hwnd, nullptr, FALSE);
          }
          return 0;
        }
        if (g_mac && g_mac->showing_pc_bridge()) {
          return 0;
        }
        if (x >= g.screen_client.left && x < g.screen_client.right &&
            y >= g.screen_client.top && y < g.screen_client.bottom &&
            (!g_mac || g_mac->powered())) {
          capture_mouse(hwnd);
        }
        return 0;
      }
      if (!g_swallow_capture_click && g_mac) {
        g_mac->set_mouse_buttons((wp & MK_LBUTTON) != 0, (wp & MK_RBUTTON) != 0);
      }
      return 0;
    }
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
    case WM_MBUTTONUP: {
      if (g_swallow_capture_click) {
        if ((wp & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON)) == 0) {
          g_swallow_capture_click = false;
        }
        return 0;
      }
      if (g_mouse_captured && g_mac) {
        g_mac->set_mouse_buttons((wp & MK_LBUTTON) != 0, (wp & MK_RBUTTON) != 0);
      } else if (g_mac) {
        g_mac->set_mouse_buttons(false, false);
      }
      return 0;
    }
    case WM_TIMER:
      step_realtime_emulation(hwnd);
      return 0;
    case WM_DROPFILES:
      handle_dropped_files(hwnd, reinterpret_cast<HDROP>(wp), -1);
      return 0;
    case WM_PAINT: {
      const ULONGLONG started = GetTickCount64();
      paint(hwnd);
      g_paint_ended_ms = GetTickCount64();
      g_paint_took_ms = g_paint_ended_ms - started;
      return 0;
    }
    case WM_DESTROY:
      release_mouse();
      save_roms();
      if (g_mac) {
        g_mac->flush_floppy(0);
        g_mac->flush_floppy(1);
      }
      g_audio.shutdown();
      PostQuitMessage(0);
      return 0;
    default: return DefWindowProcW(hwnd, msg, wp, lp);
  }
}

void add_cpu_choices(HMENU menu) {
  static constexpr const wchar_t* texts[a500::kCpuChoices] = {
      L"68030 with MMU, 68881 FPU", L"68030 with MMU, 68882 FPU", L"68040 with MMU and FPU", L"68060 with MMU and FPU",
      L"68060-64, 64-bit, with MMU and FPU"};
  for (int i = 0; i < a500::kCpuChoices; ++i) AppendMenuW(menu, MF_STRING, kIdCpuChoice + i, texts[i]);
}

// The short menu bar: floppy, IDE and SCSI disks, CD-ROM, CPU, monitor and ROMs.
HMENU make_short_menu() {
  HMENU bar = CreateMenu();
  const auto add = [](HMENU menu, int id, const wchar_t* text) {
    AppendMenuW(menu, id == 0 ? MF_SEPARATOR : MF_STRING, static_cast<UINT_PTR>(id), id == 0 ? nullptr : text);
  };
  const auto menu = [&](const wchar_t* title) {
    HMENU m = CreateMenu();
    AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(m), title);
    return m;
  };
  HMENU floppy = menu(L"Floppy");
  add(floppy, kIdInsert0, L"Insert disk in DF0...");
  add(floppy, kIdEject0, L"Eject DF0");
  add(floppy, 0, nullptr);
  add(floppy, kIdInsert1, L"Insert disk in DF1...");
  add(floppy, kIdEject1, L"Eject DF1");
  add(floppy, 0, nullptr);
  add(floppy, kIdMkAdf, L"Create blank disk (880 KB)...");
  add(floppy, kIdRebootFromDf0, L"Restart from DF0");

  HMENU ide = menu(L"IDE Hard Disk");
  add(ide, kIdHdAttach + 0, L"Attach HD0...");
  add(ide, kIdHdDetach + 0, L"Detach HD0");
  add(ide, kIdHdRo + 0, L"HD0 read-only");
  add(ide, 0, nullptr);
  add(ide, kIdHdAttach + 1, L"Attach HD1...");
  add(ide, kIdHdDetach + 1, L"Detach HD1");
  add(ide, kIdHdRo + 1, L"HD1 read-only");

  HMENU scsi = menu(L"SCSI Hard Disk");
  add(scsi, kIdScsiHd0Attach, L"Attach HD0 (SCSI ID 0)...");
  add(scsi, kIdScsiHd0Detach, L"Detach HD0");
  add(scsi, kIdScsiHdRo + 0, L"HD0 read-only");
  add(scsi, 0, nullptr);
  add(scsi, kIdScsiHd1Attach, L"Attach HD1 (SCSI ID 1)...");
  add(scsi, kIdScsiHd1Detach, L"Detach HD1");
  add(scsi, kIdScsiHdRo + 1, L"HD1 read-only");

  HMENU cd = menu(L"SCSI CD-ROM");
  add(cd, kIdCdInsert, L"Insert CD (.iso, .cue, .bin, .img)...");
  add(cd, kIdCdEject, L"Eject CD");

  HMENU cpu = menu(L"CPU");
  add_cpu_choices(cpu);
  add(cpu, 0, nullptr);
  add(cpu, kIdCpuJitMax, L"As fast as this PC can (JIT)");
  add(cpu, kIdCpuJit66, L"68060 at 66 MHz, 110 MIPS (JIT)");
  add(cpu, kIdCpu28, L"Turbo, without JIT");
  add(cpu, kIdCpu14, L"Fast, without JIT");
  add(cpu, kIdCpu7, L"Normal, without JIT");

  HMENU monitor = menu(L"Monitor");
  for (int i = 0; i < kViewResCount; ++i) {
    AppendMenuW(monitor, MF_STRING | (i == kDefaultViewResIdx ? MF_CHECKED : 0), kIdViewResBase + i, kViewRes[i].label);
  }
  add(monitor, 0, nullptr);
  add(monitor, kIdVidPal, L"PAL (50 Hz)");
  add(monitor, kIdVidNtsc, L"NTSC (60 Hz)");
  add(monitor, 0, nullptr);
  add(monitor, kIdBezel1084, L"Monitor frame");
  add(monitor, kIdVidEffects, L"Display effects...");

  HMENU rom = menu(L"ROM");
  add(rom, kIdLoadRom, L"Load Kickstart ROM...");
  add(rom, kIdLoadExt, L"Load extended ROM...");
  HMENU kick = CreateMenu();
  for (const auto& [id, text] : std::initializer_list<std::pair<int, const wchar_t*>>{
           {kIdRomKick11, L"Kickstart 1.1"}, {kIdRomKick12, L"Kickstart 1.2"}, {kIdRomKick13, L"Kickstart 1.3"},
           {kIdRomKick204, L"Kickstart 2.04"}, {kIdRomKick205, L"Kickstart 2.05"}, {kIdRomKick30_A1200, L"Kickstart 3.0 (A1200)"},
           {kIdRomKick30_A4000, L"Kickstart 3.0 (A4000)"}, {kIdRomKick31, L"Kickstart 3.1 (A600)"},
           {kIdRomKick31_A1200, L"Kickstart 3.1 (A1200)"}, {kIdRomKick31_A3000, L"Kickstart 3.1 (A3000)"},
           {kIdRomKick31_A4000, L"Kickstart 3.1 (A4000)"}, {kIdRomKick31_A4000T, L"Kickstart 3.1 (A4000T)"}}) {
    add(kick, id, text);
  }
  AppendMenuW(rom, MF_POPUP, reinterpret_cast<UINT_PTR>(kick), L"ROMs in the roms folder");
  add(rom, 0, nullptr);
  add(rom, kIdReset, L"Reset the Amiga");

  HMENU shared = menu(L"Shared Folder");
  add(shared, kIdOpenSharedFolder, L"Open the folder that is PC: on the Amiga");
  return bar;
}

HMENU make_menu() {
  if (!g_all_menus) return make_short_menu();
  HMENU bar = CreateMenu();
  HMENU file = CreateMenu();
  AppendMenuW(file, MF_STRING, kIdLoadRom, L"Load Kickstart ROM...");
  AppendMenuW(file, MF_STRING, kIdLoadExt, L"Load extended ROM...");
  AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(file, MF_STRING, kIdInsert0, L"Insert ADF / Mount .LHA in DF0...");
  AppendMenuW(file, MF_STRING, kIdEject0, L"Eject DF0");
  AppendMenuW(file, MF_STRING, kIdInsert1, L"Insert ADF / Mount .LHA in DF1...");
  AppendMenuW(file, MF_STRING, kIdEject1, L"Eject DF1");
  AppendMenuW(file, MF_STRING, kIdMountLha0, L"Mount .LHA Archive as Virtual Drive in DF0:...");
  AppendMenuW(file, MF_STRING, kIdMountLha1, L"Mount .LHA Archive as Virtual Drive in DF1:...");
  AppendMenuW(file, MF_STRING, kIdLoadHdf, L"Attach hardfile...");
  AppendMenuW(file, MF_STRING, kIdLoadBoot, L"Load GVP / Guru boot ROM...");
  AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(file, MF_STRING, kIdSnapSaveDefault, L"Save Setup Snapshot as Default (Use on Next Load)");
  AppendMenuW(file, MF_STRING, kIdSnapLoadDefault, L"Reload Default Setup Snapshot");
  AppendMenuW(file, MF_STRING, kIdSnapSaveFile, L"Save Setup Snapshot to File... (*.a500snap)");
  AppendMenuW(file, MF_STRING, kIdSnapLoadFile, L"Load Setup Snapshot from File... (*.a500snap)");
  AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(file, MF_STRING, kIdOpenSwSearch, L"Software Search && Download (Aminet / Archives)...");
  AppendMenuW(file, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(file, MF_STRING, kIdExit, L"Exit");
  HMENU emu = CreateMenu();
  AppendMenuW(emu, MF_STRING, kIdReset, L"Reset");
  AppendMenuW(emu, MF_STRING, kIdRebootFromDf0, L"Reboot HD Model from DF0: (Keep Hard Drives Attached)");
  AppendMenuW(emu, MF_STRING, kIdRestoreAllAndReset, L"Restore All && Reset (Original Boot HD + Remove All Expansions)");
  AppendMenuW(emu, MF_STRING, kIdPause, L"Pause");
  AppendMenuW(emu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(emu, MF_STRING, kIdOpenAsmIde, L"680x0 Assembler IDE, Disassembler && Machine Code Monitor...");
  AppendMenuW(emu, MF_STRING, kIdEnterDebugger, L"Break into 680x0 Live Debugger (Step / Breakpoints / Hex Viewer)...");
  AppendMenuW(emu, MF_STRING, kIdChipsetInspector, L"Running System Monitor (CPU, Chipset, Memory && AutoConfig)...");
  AppendMenuW(emu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(emu, MF_STRING, kIdEmuTurboFloppy, L"Turbo Floppy Drive (Max Load Speed)");
  AppendMenuW(emu, MF_STRING, kIdEmuTurboHd, L"Turbo Hard Drive (Max Load Speed)");
  HMENU opt = CreateMenu();
  AppendMenuW(opt, MF_STRING, kIdOpenModelCarousel, L"Select Amiga Model (3D Rotating Cylinder Carousel)...");
  AppendMenuW(opt, MF_STRING, kIdModelWalker, L"Amiga Walker [PROTOTYPE] (68030 @ 33 MHz, Toni XC4013 FPGA, 2 MB AGA + 8 MB SIMM, KS 3.2 v43.1, 40 MB E-IDE HD)");
  AppendMenuW(opt, MF_STRING, kIdModelA1200HDPiStorm, L"Amiga 1200HD + PiStorm32-Lite (RPi 3A+ Emu68 v1.1 68040 JIT @ 100 MHz, 2 MB AGA + 256 MB Fast, VideoCore RTG, WiFi, 40 MB WB 3.1 + Emu68 HD)");
  AppendMenuW(opt, MF_STRING, kIdModelA1200HDVampire, L"Amiga 1200HD + Apollo Vampire 1200 V2 (Apollo Core 68080 @ 80 MHz, 2 MB AGA + 128 MB Fast, SAGA v3.4 RTG + ARNE Audio, 40 MB CoffinOS R65 HD)");
  AppendMenuW(opt, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(opt, MF_STRING, kIdModelPegasos2G3, L"Genesi Pegasos II G3 [PowerPC AmigaNG] (IBM 750CXe @ 600 MHz, MV64361 + VT8231, ATI Radeon 9200 AGP, 512 MB DDR, 4x IDE, Floppy, OS4.1)");
  AppendMenuW(opt, MF_STRING, kIdModelPegasos2G4, L"Genesi Pegasos II G4 [PowerPC AmigaNG] (Freescale MPC7447 @ 1 GHz AltiVec, MV64361 + VT8231, ATI Radeon 9250 AGP, 1 GB DDR, 4x IDE, Floppy, OS4.1)");
  AppendMenuW(opt, MF_STRING, kIdModelSam460ex, L"AmigaOne 500 [ACube Sam460ex] (AMCC PPC460EX @ 1.15 GHz, 2 GB DDR2, SM502 / Radeon HD 4650, ALC655 5.1, 500 GB AmigaOne Folder, U-Boot, OS4 / MorphOS / Linux)");
  AppendMenuW(opt, MF_STRING, kIdModelSam460cr, L"ACube Sam460cr [PowerPC AmigaNG] (AMCC PPC460EX @ 1.10 GHz, 2 GB DDR2, Radeon HD 4650, Envy24HT PCIe x1, SiI3512/3114 SATA, 500 GB AmigaOne Folder, U-Boot)");
  AppendMenuW(opt, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(opt, MF_STRING, kIdCoffinMountAdf0, L"Mount Apollo Vampire CoffinOS R65 (68080 SAGA) Install Disk in DF0:...");
  AppendMenuW(opt, MF_STRING, kIdCoffinAttachHd, L"Attach Apollo Vampire CoffinOS R65 Pre-Installed 40 MB Hard Drive (DH0:)...");
  AppendMenuW(opt, MF_SEPARATOR, 0, nullptr);
  HMENU walker_menu = CreateMenu();
  AppendMenuW(walker_menu, MF_STRING | MF_CHECKED, kIdWalkerCpu33, L"CPU: Motorola MC68030FE33B @ 33 MHz (On-Chip MMU — CeBIT '96 Prototype)");
  AppendMenuW(walker_menu, MF_STRING, kIdWalkerCpu40, L"CPU: Motorola MC68EC030 @ 40 MHz (Production Target Spec)");
  AppendMenuW(walker_menu, MF_STRING | MF_CHECKED, kIdWalkerFpu, L"FPU: Motorola MC68882 Math Coprocessor Socket Populated");
  AppendMenuW(walker_menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(walker_menu, MF_STRING, kIdWalkerRam0, L"Toni XC4013 32-Bit Dual-SIMM Fast RAM ($06000000): 0 MB");
  AppendMenuW(walker_menu, MF_STRING, kIdWalkerRam4, L"Toni XC4013 32-Bit Dual-SIMM Fast RAM ($05E00000..$061FFFFF): 4 MB");
  AppendMenuW(walker_menu, MF_STRING | MF_CHECKED, kIdWalkerRam8, L"Toni XC4013 32-Bit Dual-SIMM Fast RAM ($05C00000..$063FFFFF): 8 MB (CeBIT '96 Default)");
  AppendMenuW(walker_menu, MF_STRING, kIdWalkerRam16, L"Toni XC4013 32-Bit Dual-SIMM Fast RAM ($05800000..$067FFFFF): 16 MB");
  AppendMenuW(walker_menu, MF_STRING, kIdWalkerRam32, L"Toni XC4013 32-Bit Dual-SIMM Fast RAM ($05000000..$06FFFFFF): 32 MB");
  AppendMenuW(walker_menu, MF_STRING, kIdWalkerRam64, L"Toni XC4013 32-Bit Dual-SIMM Fast RAM ($04000000..$07FFFFFF): 64 MB");
  AppendMenuW(walker_menu, MF_STRING, kIdWalkerRam96, L"Toni XC4013 32-Bit Dual-SIMM Fast RAM ($02000000..$07FFFFFF): 96 MB (Max 64M+32M)");
  AppendMenuW(walker_menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(walker_menu, MF_STRING, kIdWalkerMountWb0, L"Insert ESCOM Amiga Walker Workbench 3.2 (40.42) Install Disk in DF0:");
  AppendMenuW(walker_menu, MF_STRING, kIdWalkerManual, L"Amiga Walker [PROTOTYPE] Reverse-Engineered Hardware & Chipset Technical Manual...");
  AppendMenuW(opt, MF_POPUP, reinterpret_cast<UINT_PTR>(walker_menu), L"Amiga Walker [PROTOTYPE] Chipset, CPU && Toni SIMM Options");
  AppendMenuW(opt, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(opt, MF_STRING, kIdSnapSaveDefault, L"Save Setup Snapshot as Default (Use on Next Load)");
  AppendMenuW(opt, MF_STRING, kIdSnapLoadDefault, L"Reload Default Setup Snapshot");
  AppendMenuW(opt, MF_STRING, kIdSnapSaveFile, L"Save Setup Snapshot to File... (*.a500snap)");
  AppendMenuW(opt, MF_STRING, kIdSnapLoadFile, L"Load Setup Snapshot from File... (*.a500snap)");
  AppendMenuW(opt, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(opt, MF_STRING, kIdSlow, L"Trapdoor RAM (512 KB A501 Slow / +1 MB A501+/A601 Chip)");
  AppendMenuW(opt, MF_STRING, kIdRam0, L"GVP RAM 0 MB (A500 Series)");
  AppendMenuW(opt, MF_STRING, kIdRam2, L"GVP RAM 2 MB (A500 Series)");
  AppendMenuW(opt, MF_STRING, kIdRam4, L"GVP RAM 4 MB (A500 Series)");
  AppendMenuW(opt, MF_STRING, kIdRam8, L"GVP RAM 8 MB (A500 Series)");
  AppendMenuW(opt, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(opt, MF_STRING | MF_CHECKED, kIdVidPal, L"Video Standard: PAL (50 Hz, Default)");
  AppendMenuW(opt, MF_STRING, kIdVidNtsc, L"Video Standard: NTSC (60 Hz)");
  HMENU video = CreateMenu();
  AppendMenuW(video, MF_STRING, kIdVidInputToggle, L"Switch Monitor Display Input (Amiga / RTG / RPi / PC Bridge)");
  AppendMenuW(video, MF_STRING | MF_CHECKED, kIdVidInputAuto, L"Monitor Input: Auto (RTG When Graphics Card Active)");
  AppendMenuW(video, MF_STRING, kIdVidInputAmiga, L"Monitor Input: Amiga Native (RGB / OCS / ECS / AGA)");
  AppendMenuW(video, MF_STRING, kIdVidInputRtg, L"Monitor Input: RTG Graphics Card (SAGA / PiStorm / Picasso96 / CGX / Voodoo)");
  AppendMenuW(video, MF_STRING, kIdVidInputRpi, L"Monitor Input: RPi 3 Direct HDMI (PiStorm Settings / SD / Console)");
  AppendMenuW(video, MF_STRING, kIdVidInputPcBridge, L"Monitor Input: PC Bridgeboard Display (CGA / VGA Text)");
  AppendMenuW(video, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(video, MF_STRING, kIdRpiAttachSd, L"PiStorm RPi 3: Attach microSD Card Image (.img)...");
  AppendMenuW(video, MF_STRING, kIdRpiEjectSd, L"PiStorm RPi 3: Eject microSD Card");
  AppendMenuW(video, MF_STRING, kIdRpiReboot, L"PiStorm RPi 3: Reboot Raspberry Pi");
  AppendMenuW(video, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(video, MF_STRING, kIdVidRgb, L"RGB (clean)");
  AppendMenuW(video, MF_STRING, kIdVidComp, L"A520 composite");
  AppendMenuW(video, MF_STRING, kIdVidRf, L"A520 RF");
  AppendMenuW(video, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(video, MF_STRING | MF_CHECKED, kIdVidPal, L"PAL (50 Hz, 312/313 lines — Default)");
  AppendMenuW(video, MF_STRING, kIdVidNtsc, L"NTSC (60 Hz, 262/263 lines)");
  AppendMenuW(video, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(video, MF_STRING, kIdBezel1084, L"Commodore 1084 Monitor Bezel");
  AppendMenuW(video, MF_STRING, kIdVidEffects, L"Display Effects...");
  auto add_port = [](HMENU menu, int base, int selected) {
    const wchar_t* names[4] = {L"Mouse", L"Gamepad", L"Keyboard joystick", L"None"};
    for (int i = 0; i < 4; ++i)
      AppendMenuW(menu, MF_STRING | (i == selected ? MF_CHECKED : 0), base + i, names[i]);
  };
  HMENU side = CreateMenu();
  AppendMenuW(side, MF_STRING | MF_CHECKED, kIdSideHd, L"GVP HD8+");
  AppendMenuW(side, MF_STRING, kIdSideA530, L"GVP A530");
  AppendMenuW(side, MF_STRING, kIdSideA570, L"Commodore A570 CD-ROM (A500 / A500+)");
  AppendMenuW(side, MF_STRING, kIdSideNone, L"No Side Expansion");
  AppendMenuW(side, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(side, MF_STRING, kIdA570Ram2MB, L"A570 2 MB Fast RAM Expansion");
  AppendMenuW(side, MF_STRING, kIdA570UtilDisk, L"Mount A570 Original Utility Disk (DF0:)");
  AppendMenuW(side, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(side, MF_STRING, kIdFpu, L"68882 FPU");
  AppendMenuW(side, MF_STRING, kIdPc286, L"PC286 module");
  const int mhz[4] = {25, 33, 40, 50};
  for (int i = 0; i < 4; ++i) {
    wchar_t t[40];
    wsprintfW(t, L"68EC030 / 68882  %d MHz", mhz[i]);
    AppendMenuW(side, MF_STRING | (mhz[i] == 40 ? MF_CHECKED : 0), kIdA530Clk + i, t);
  }
  const wchar_t* rams[5] = {L"A530 RAM 0 MB", L"A530 RAM 1 MB", L"A530 RAM 2 MB", L"A530 RAM 4 MB",
                            L"A530 RAM 8 MB"};
  for (int i = 0; i < 5; ++i)
    AppendMenuW(side, MF_STRING | (i == 3 ? MF_CHECKED : 0), kIdA530Ram + i, rams[i]);
  HMENU a600acc = CreateMenu();
  AppendMenuW(a600acc, MF_STRING | MF_CHECKED, kIdA600AccelNone, L"None (Stock 68000)");
  AppendMenuW(a600acc, MF_STRING, kIdA600AccelA620, L"Apollo A620 (68020 25 MHz + 68882 25 MHz)");
  AppendMenuW(a600acc, MF_STRING, kIdA600AccelA630, L"Apollo A630 / Viper 630 (68030 MMU + 68882)");
  AppendMenuW(a600acc, MF_STRING, kIdA600AccelViper080, L"Apollo Viper 68080 (68080 AMMX + FPU + MMU @ 80 MHz)");
  AppendMenuW(a600acc, MF_SEPARATOR, 0, nullptr);
  const int a620_mb[4] = {1, 2, 4, 8};
  for (int i = 0; i < 4; ++i) {
    wchar_t t[40];
    wsprintfW(t, L"A620 CPU Fast RAM %d MB", a620_mb[i]);
    AppendMenuW(a600acc, MF_STRING, kIdA620Ram + i, t);
  }
  AppendMenuW(a600acc, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a600acc, MF_STRING, kIdA630Clk33, L"A630 68030 / 68882  33 MHz");
  AppendMenuW(a600acc, MF_STRING, kIdA630Clk50, L"A630 68030 / 68882  50 MHz");
  const int a630_mb[4] = {4, 8, 16, 32};
  for (int i = 0; i < 4; ++i) {
    wchar_t t[40];
    wsprintfW(t, L"A630 CPU Fast RAM %d MB", a630_mb[i]);
    AppendMenuW(a600acc, MF_STRING, kIdA630Ram + i, t);
  }
  AppendMenuW(a600acc, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a600acc, MF_STRING, kIdA601None, L"No A601 Trapdoor RAM (1 MB Base Chip RAM)");
  AppendMenuW(a600acc, MF_STRING, kIdA601_512, L"Commodore A601 +512 KB (1.5 MB Chip RAM)");
  AppendMenuW(a600acc, MF_STRING, kIdA601_1024, L"Commodore A601 +1 MB (2 MB Chip RAM)");
  AppendMenuW(a600acc, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a600acc, MF_STRING, kIdMmuMapRom, L"68030 MMU Copy Kickstart to Fast RAM (MapROM)");
  AppendMenuW(side, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(side, MF_POPUP, reinterpret_cast<UINT_PTR>(a600acc), L"A600 Accelerator & A601 RAM (A600 / 600HD)");
  HMENU a1200acc = CreateMenu();
  AppendMenuW(a1200acc, MF_STRING | MF_CHECKED, kIdA1200AccelNone, L"None (Stock 68EC020 @ 14.18 MHz)");
  AppendMenuW(a1200acc, MF_STRING, kIdA1200AccelVampire080, L"Apollo Vampire 1200 V2 (68080 Viper: AMMX + FPU + MMU @ 80 MHz)");
  AppendMenuW(a1200acc, MF_STRING, kIdA1200AccelBlizzPpc, L"Phase 5 Blizzard PPC (PowerPC 603e 160/200/240/250 MHz + 68LC040/68040/68060 + Fast SCSI-II)");
  AppendMenuW(a1200acc, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a1200acc, MF_STRING, kIdA1200VampRam4, L"Accelerator 32-bit Fast RAM: 4 MB");
  AppendMenuW(a1200acc, MF_STRING, kIdA1200VampRam8, L"Accelerator 32-bit Fast RAM: 8 MB");
  AppendMenuW(a1200acc, MF_STRING, kIdA1200VampRam16, L"Accelerator 32-bit Fast RAM: 16 MB");
  AppendMenuW(a1200acc, MF_STRING | MF_CHECKED, kIdA1200VampRam32, L"Accelerator 32-bit Fast RAM: 32 MB");
  AppendMenuW(a1200acc, MF_STRING, kIdA1200VampRam64, L"Accelerator 32-bit Fast RAM: 64 MB");
  AppendMenuW(a1200acc, MF_STRING, kIdA1200VampRam128, L"Accelerator 32-bit Fast RAM: 128 MB");
  AppendMenuW(a1200acc, MF_STRING, kIdA1200VampRam256, L"Accelerator 32-bit Fast RAM: 256 MB (Blizzard PPC)");
  AppendMenuW(a1200acc, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a1200acc, MF_STRING, kIdBlizzPpc68kLC040, L"Blizzard PPC 68k Companion CPU: Motorola MC68LC040 (MMU, No FPU)");
  AppendMenuW(a1200acc, MF_STRING, kIdBlizzPpc68k040, L"Blizzard PPC 68k Companion CPU: Motorola MC68040 (Full FPU + MMU)");
  AppendMenuW(a1200acc, MF_STRING | MF_CHECKED, kIdBlizzPpc68k060, L"Blizzard PPC 68k Companion CPU: Motorola MC68060 (Superscalar FPU + MMU)");
  AppendMenuW(a1200acc, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a1200acc, MF_STRING, kIdBlizzPpc603e160, L"Blizzard PPC PowerPC 603e Clock: 160 MHz");
  AppendMenuW(a1200acc, MF_STRING, kIdBlizzPpc603e200, L"Blizzard PPC PowerPC 603e Clock: 200 MHz");
  AppendMenuW(a1200acc, MF_STRING | MF_CHECKED, kIdBlizzPpc603e240, L"Blizzard PPC PowerPC 603e Clock: 240 MHz");
  AppendMenuW(a1200acc, MF_STRING, kIdBlizzPpc603e250, L"Blizzard PPC PowerPC 603e Clock: 250 MHz");
  AppendMenuW(a1200acc, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a1200acc, MF_STRING, kIdBlizzPpc68kMhz25, L"Blizzard PPC 68k Clock: 25 MHz");
  AppendMenuW(a1200acc, MF_STRING, kIdBlizzPpc68kMhz33, L"Blizzard PPC 68k Clock: 33 MHz");
  AppendMenuW(a1200acc, MF_STRING, kIdBlizzPpc68kMhz40, L"Blizzard PPC 68k Clock: 40 MHz");
  AppendMenuW(a1200acc, MF_STRING | MF_CHECKED, kIdBlizzPpc68kMhz50, L"Blizzard PPC 68k Clock: 50 MHz");
  AppendMenuW(a1200acc, MF_STRING, kIdBlizzPpc68kMhz60, L"Blizzard PPC 68k Clock: 60 MHz");
  AppendMenuW(a1200acc, MF_STRING, kIdBlizzPpc68kMhz66, L"Blizzard PPC 68k Clock: 66 MHz");
  AppendMenuW(a1200acc, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a1200acc, MF_STRING, kIdDrvBlizzPpc, L"Insert Phase 5 Blizzard PPC Install Disk (DF0:)");
  AppendMenuW(a1200acc, MF_STRING, kIdManBlizzPpc, L"Phase 5 Blizzard PPC Reference Manual...");
  AppendMenuW(side, MF_POPUP, reinterpret_cast<UINT_PTR>(a1200acc), L"A1200 Accelerator && Blizzard PPC (A1200 / 1200HD)");
  HMENU pcmcia = CreateMenu();
  AppendMenuW(pcmcia, MF_STRING | MF_CHECKED, kIdPcmciaNone, L"Empty");
  AppendMenuW(pcmcia, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(pcmcia, MF_STRING, kIdPcmciaSram1, L"SRAM Card 1 MB (Slow/Fast Memory)");
  AppendMenuW(pcmcia, MF_STRING, kIdPcmciaSram2, L"SRAM Card 2 MB (Slow/Fast Memory)");
  AppendMenuW(pcmcia, MF_STRING, kIdPcmciaSram4, L"SRAM Card 4 MB (Slow/Fast Memory)");
  AppendMenuW(pcmcia, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(pcmcia, MF_STRING, kIdPcmciaFlash1, L"Flash Storage Card 1 MB (Persistent)");
  AppendMenuW(pcmcia, MF_STRING, kIdPcmciaFlash2, L"Flash Storage Card 2 MB (Persistent)");
  AppendMenuW(pcmcia, MF_STRING, kIdPcmciaFlash4, L"Flash Storage Card 4 MB (Persistent)");
  AppendMenuW(pcmcia, MF_STRING, kIdPcmciaFlashFile, L"Set Flash Storage Backing File...");
  AppendMenuW(pcmcia, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(pcmcia, MF_STRING, kIdPcmciaWifi, L"Prism2 802.11b WiFi (MA401 / Host Network)");
  AppendMenuW(side, MF_POPUP, reinterpret_cast<UINT_PTR>(pcmcia), L"A600 PCMCIA Slot (<= 4 MB 24-bit RAM)");
  HMENU cdtv_exp = CreateMenu();
  AppendMenuW(cdtv_exp, MF_STRING, kIdCdtvFmv, L"CDTV FMV Expansion (MPEG-1)");
  AppendMenuW(cdtv_exp, MF_STRING, kIdCdtvScsiEnable, L"Commodore CDTV-SCSI / A570-SCSI Controller (cdtvscsi.device)");
  AppendMenuW(cdtv_exp, MF_STRING, kIdCdtvExtFloppy, L"CDTV External Floppy Drive (1x DF0:)");
  AppendMenuW(side, MF_POPUP, reinterpret_cast<UINT_PTR>(cdtv_exp), L"CDTV Expansions (CDTV Only)");
  HMENU cd32_exp = CreateMenu();
  AppendMenuW(cd32_exp, MF_STRING | MF_CHECKED, kIdCd32Fmv, L"Commodore CD32 Full Motion Video (FMV) Cartridge (CL450 + L64111 MPEG-1)");
  AppendMenuW(cd32_exp, MF_STRING, kIdCd32ExtFloppy, L"CD32 External Floppy Drive (1x DF0:)");
  AppendMenuW(side, MF_POPUP, reinterpret_cast<UINT_PTR>(cd32_exp), L"CD32 Expansions (CD32 Only)");
  HMENU a1k_exp = CreateMenu();
  AppendMenuW(a1k_exp, MF_STRING, kIdA1000_A1050, L"Commodore A1050 +256 KB Chip RAM (512 KB Total Chip)");
  AppendMenuW(a1k_exp, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a1k_exp, MF_STRING, kIdA1000FastNone, L"No Zorro II Fast RAM");
  AppendMenuW(a1k_exp, MF_STRING, kIdA1000FastMicron, L"Micron Amiga Memory 1000 (2 MB Zorro II Fast RAM)");
  AppendMenuW(a1k_exp, MF_STRING, kIdA1000FastGarg10, L"Commodore / Byte by Byte GargantuaRAM 1 MB Fast RAM");
  AppendMenuW(a1k_exp, MF_STRING, kIdA1000FastGarg15, L"Commodore / Byte by Byte GargantuaRAM 1.5 MB Fast RAM");
  AppendMenuW(a1k_exp, MF_STRING, kIdA1000FastGarg20, L"Commodore / Byte by Byte GargantuaRAM 2 MB Fast RAM");
  AppendMenuW(a1k_exp, MF_STRING, kIdA1000FastGarg40, L"Commodore / Byte by Byte GargantuaRAM 4 MB Fast RAM");
  AppendMenuW(a1k_exp, MF_STRING, kIdA1000FastGarg80, L"Commodore / Byte by Byte GargantuaRAM 8 MB Fast RAM");
  AppendMenuW(side, MF_POPUP, reinterpret_cast<UINT_PTR>(a1k_exp), L"Amiga 1000 Expansions (A1000 Only)");
  HMENU a500_exp = CreateMenu();
  AppendMenuW(a500_exp, MF_STRING, kIdA500TrapNone, L"No Trapdoor RAM (512 KB Base Chip RAM)");
  AppendMenuW(a500_exp, MF_STRING, kIdA500TrapA501, L"Commodore A501 512 KB Slow/Fast RAM");
  AppendMenuW(a500_exp, MF_STRING, kIdA500TrapA501P, L"Commodore A501+ 1 MB Chip RAM");
  AppendMenuW(a500_exp, MF_STRING, kIdA500TrapMTec2M, L"M-Tec M52MB 2 MB Slow RAM");
  AppendMenuW(a500_exp, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a500_exp, MF_STRING, kIdA500FastNone, L"No Side Zorro II Fast RAM Card");
  AppendMenuW(a500_exp, MF_STRING, kIdA500FastMicron, L"Micron A500 2 MB Fast RAM");
  AppendMenuW(a500_exp, MF_STRING, kIdA500FastExp2, L"PP&&S EXP-8000+ 2 MB Fast RAM");
  AppendMenuW(a500_exp, MF_STRING, kIdA500FastExp4, L"PP&&S EXP-8000+ 4 MB Fast RAM");
  AppendMenuW(a500_exp, MF_STRING, kIdA500FastExp8, L"PP&&S EXP-8000+ 8 MB Fast RAM");
  AppendMenuW(a500_exp, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a500_exp, MF_STRING, kIdExp8000Cpu00, L"PP&&S EXP-8000+ CPU: MC68000");
  AppendMenuW(a500_exp, MF_STRING, kIdExp8000Cpu10, L"PP&&S EXP-8000+ CPU: MC68010");
  AppendMenuW(a500_exp, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a500_exp, MF_STRING, kIdExp8000FpuNone, L"PP&&S EXP-8000+ FPU: None");
  AppendMenuW(a500_exp, MF_STRING, kIdExp8000Fpu12, L"PP&&S EXP-8000+ FPU: MC68882 @ 12 MHz");
  AppendMenuW(a500_exp, MF_STRING, kIdExp8000Fpu16, L"PP&&S EXP-8000+ FPU: MC68882 @ 16 MHz");
  AppendMenuW(a500_exp, MF_STRING, kIdExp8000Fpu25, L"PP&&S EXP-8000+ FPU: MC68882 @ 25 MHz");
  AppendMenuW(a500_exp, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a500_exp, MF_STRING | MF_CHECKED, kIdA500A562Rtc, L"3-State A562 Battery-Backed Up Clock (Host Time && Date)");
  AppendMenuW(side, MF_POPUP, reinterpret_cast<UINT_PTR>(a500_exp), L"Amiga 500 Memory, EXP-8000+ && A562 Clock (A500 Only)");
  HMENU z2_exp = CreateMenu();
  AppendMenuW(z2_exp, MF_STRING, kIdZ2RamNone, L"No Zorro II RAM Card");
  AppendMenuW(z2_exp, MF_STRING, kIdZ2RamA2052, L"Commodore A2052 2 MB Fast RAM (A1500 / A2000)");
  AppendMenuW(z2_exp, MF_STRING, kIdZ2RamA2058_2, L"Commodore A2058 2 MB Zorro II Fast RAM");
  AppendMenuW(z2_exp, MF_STRING, kIdZ2RamA2058_4, L"Commodore A2058 4 MB Zorro II Fast RAM");
  AppendMenuW(z2_exp, MF_STRING, kIdZ2RamA2058_8, L"Commodore A2058 8 MB Zorro II Fast RAM");
  AppendMenuW(z2_exp, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(z2_exp, MF_STRING, kIdA2232Enable, L"Commodore A2232 7-Port Serial Interface Board");
  AppendMenuW(z2_exp, MF_STRING, kIdA2232OutFile, L"Set A2232 Serial-to-File Output Path...");
  AppendMenuW(z2_exp, MF_STRING, kIdA2232InFile, L"Set A2232 File-to-Serial Input Path...");
  AppendMenuW(z2_exp, MF_STRING, kIdA2232Disk, L"Mount Commodore A2232 Setup Disk (drivers/)");
  AppendMenuW(side, MF_POPUP, reinterpret_cast<UINT_PTR>(z2_exp), L"Zorro II RAM && A2232 Serial (A1500/A2000/A3000)");
  HMENU a3k_acc = CreateMenu();
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccNone, L"None (Motherboard 68030 / 68040)");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccGForce, L"GVP G-Force 040 (MC68040 @ 25/28/33/40 MHz + 0..64 MB + Fast SCSI-II)");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccApollo40, L"Apollo 3040 (MC68040 @ 28/33/40 MHz + 4/8/16/32 MB + Slow SCSI)");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccApollo60, L"Apollo 3060 (MC68060 @ 50/60 MHz + 4/8/16/32 MB + Slow SCSI)");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccA3640, L"Commodore A3640 (MC68LC040 @ 25 MHz, No FPU, 0 MB Card RAM)");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccViper080, L"Apollo Viper 68080 (68080 AMMX + FPU + MMU @ 80 MHz + 32 MB RAM)");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccBlizz4030, L"Phase 5 Blizzard 4030 (MC68030 + 68882 @ 25/33/40/50 MHz + MapROM)");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccCsMk2, L"Phase 5 CyberStorm Mk II (MC68040/060 @ 25..66 MHz + 0..128 MB + SCSI-II)");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccCsMk3, L"Phase 5 CyberStorm Mk III (MC68060 @ 50/60/66 MHz + 0..128 MB + UW-SCSI + CVPPC)");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccCsPpc, L"Phase 5 CyberStorm PPC (MC68040/060 + PowerPC 604e 150..233 MHz + UW-SCSI + CVPPC)");
  AppendMenuW(a3k_acc, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccMhz25, L"68k Clock: 25 MHz");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccMhz28, L"68k Clock: 28 MHz");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccMhz33, L"68k Clock: 33 MHz");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccMhz40, L"68k Clock: 40 MHz");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccMhz50, L"68k Clock: 50 MHz");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccMhz60, L"68k Clock: 60 MHz");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccMhz66, L"68k Clock: 66 MHz");
  AppendMenuW(a3k_acc, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccRam0, L"Card RAM: 0 MB");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccRam1, L"Card RAM: 1 MB");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccRam2, L"Card RAM: 2 MB");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccRam4, L"Card RAM: 4 MB");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccRam8, L"Card RAM: 8 MB");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccRam16, L"Card RAM: 16 MB");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccRam32, L"Card RAM: 32 MB");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccRam64, L"Card RAM: 64 MB");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kAccRam128, L"Card RAM: 128 MB");
  AppendMenuW(a3k_acc, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kDiskGForce, L"Mount GVP G-Force 040 Setup Disk (drivers/)");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kDiskApollo, L"Mount Apollo 3040/3060 Setup Disk (drivers/)");
  AppendMenuW(a3k_acc, MF_STRING, kIdA3kDiskA3640, L"Mount Commodore A3640 Setup Disk (drivers/)");
  AppendMenuW(side, MF_POPUP, reinterpret_cast<UINT_PTR>(a3k_acc), L"A3000 CPU Accelerators (A3000 Range)");
  HMENU a3k_exp = CreateMenu();
  AppendMenuW(a3k_exp, MF_STRING, kIdA3000Clk16, L"68030 / 68882  16 MHz");
  AppendMenuW(a3k_exp, MF_STRING, kIdA3000Clk25, L"68030 / 68882  25 MHz");
  AppendMenuW(a3k_exp, MF_STRING, kIdA3000Clk33, L"68030 / 68882  33 MHz (A3000T)");
  AppendMenuW(a3k_exp, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a3k_exp, MF_STRING, kIdA3000Chip1, L"Base Chip RAM  1 MB");
  AppendMenuW(a3k_exp, MF_STRING, kIdA3000Chip2, L"Base Chip RAM  2 MB");
  AppendMenuW(a3k_exp, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a3k_exp, MF_STRING, kIdA3000Fast2, L"CPU 32-bit Fast RAM  2 MB");
  AppendMenuW(a3k_exp, MF_STRING, kIdA3000Fast4, L"CPU 32-bit Fast RAM  4 MB");
  AppendMenuW(a3k_exp, MF_STRING, kIdA3000Fast8, L"CPU 32-bit Fast RAM  8 MB");
  AppendMenuW(a3k_exp, MF_STRING, kIdA3000Fast16, L"CPU 32-bit Fast RAM  16 MB");
  AppendMenuW(a3k_exp, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a3k_exp, MF_STRING, kIdA3000Z3_0, L"Zorro III Fast RAM  0 MB");
  AppendMenuW(a3k_exp, MF_STRING, kIdA3000Z3_8, L"Zorro III Fast RAM  8 MB");
  AppendMenuW(a3k_exp, MF_STRING, kIdA3000Z3_16, L"Zorro III Fast RAM  16 MB");
  AppendMenuW(a3k_exp, MF_STRING, kIdA3000Z3_32, L"Zorro III Fast RAM  32 MB");
  AppendMenuW(a3k_exp, MF_STRING, kIdA3000Z3_64, L"Zorro III Fast RAM  64 MB");
  AppendMenuW(a3k_exp, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a3k_exp, MF_STRING, kIdAmberFlicker, L"Amber Flicker Fixer (Interlaced Modes)");
  AppendMenuW(a3k_exp, MF_STRING, kIdHdFloppy, L"1.76 MB HD + 880 KB DD Floppy Drive");
  AppendMenuW(a3k_exp, MF_STRING, kIdA3000Tiga, L"Commodore A2410 TIGA Graphics Card");
  AppendMenuW(a3k_exp, MF_STRING, kIdA3000TapeFile, L"Attach SCSI Magnetic Tape Image (A3000UX)...");
  AppendMenuW(a3k_exp, MF_STRING, kIdMoAttach, L"Attach SCSI MO Drive Image (ID 2)...");
  AppendMenuW(a3k_exp, MF_STRING, kIdMoEject, L"Eject SCSI MO Drive");
  AppendMenuW(side, MF_POPUP, reinterpret_cast<UINT_PTR>(a3k_exp), L"Amiga 3000 / T / UX Options");
  HMENU a4k_acc = CreateMenu();
  AppendMenuW(a4k_acc, MF_STRING | MF_CHECKED, kIdA4kAccNone, L"None (Default A4000 CPU: A3630 68030 / A3640 68040)");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccVampire080, L"Apollo Vampire 4080 / V4 (68080 Viper: AMMX + FPU + MMU @ 80 MHz)");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccA3640, L"Commodore A3640 (Full MC68040 FPU + MMU @ 25 MHz)");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccApollo40, L"Apollo 4040 (Full MC68040 FPU + MMU @ 40 MHz)");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccApollo60, L"Apollo 4060 (Full MC68060 FPU + MMU @ 50 MHz)");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccGForce40, L"GVP G-Force 040 / 4040 (MC68040 @ 25/28/33/40 MHz + 0..64 MB + Fast SCSI-II)");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccGvp4060, L"GVP 4060 / T-Rex II (MC68040/060 @ 33..66 MHz + 0..128 MB + Fast DMA SCSI-II)");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccBlizz4030, L"Phase 5 Blizzard 4030 (MC68030 + 68882 @ 25/33/40/50 MHz + MapROM)");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccCsMk1, L"Phase 5 CyberStorm Mk I (MC68040/060 @ 25..66 MHz + 0..128 MB + Fast SCSI-II)");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccCsMk2, L"Phase 5 CyberStorm Mk II (MC68040/060 @ 25..66 MHz + 0..128 MB + Fast SCSI-II)");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccCsMk3, L"Phase 5 CyberStorm Mk III (MC68060 @ 50/60/66 MHz + 0..128 MB + UW-SCSI + CVPPC)");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccCsPpc, L"Phase 5 CyberStorm PPC (MC68040/060 + PowerPC 604e 150..233 MHz + UW-SCSI + CVPPC)");
  AppendMenuW(a4k_acc, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccMhz25, L"68k Clock: 25 MHz");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccMhz28, L"68k Clock: 28 MHz");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccMhz33, L"68k Clock: 33 MHz");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccMhz40, L"68k Clock: 40 MHz");
  AppendMenuW(a4k_acc, MF_STRING | MF_CHECKED, kIdA4kAccMhz50, L"68k Clock: 50 MHz");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccMhz60, L"68k Clock: 60 MHz");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccMhz66, L"68k Clock: 66 MHz");
  AppendMenuW(a4k_acc, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccRam0, L"Accelerator Fast RAM: 0 MB");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccRam1, L"Accelerator Fast RAM: 1 MB");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccRam2, L"Accelerator Fast RAM: 2 MB");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccRam4, L"Accelerator Fast RAM: 4 MB");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccRam8, L"Accelerator Fast RAM: 8 MB");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccRam16, L"Accelerator Fast RAM: 16 MB");
  AppendMenuW(a4k_acc, MF_STRING | MF_CHECKED, kIdA4kAccRam32, L"Accelerator Fast RAM: 32 MB");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccRam64, L"Accelerator Fast RAM: 64 MB");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kAccRam128, L"Accelerator Fast RAM: 128 MB");
  AppendMenuW(a4k_acc, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kFast2, L"Motherboard 32-bit Fast RAM: 2 MB");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kFast4, L"Motherboard 32-bit Fast RAM: 4 MB");
  AppendMenuW(a4k_acc, MF_STRING, kIdA4kFast8, L"Motherboard 32-bit Fast RAM: 8 MB");
  AppendMenuW(a4k_acc, MF_STRING | MF_CHECKED, kIdA4kFast16, L"Motherboard 32-bit Fast RAM: 16 MB");
  AppendMenuW(side, MF_POPUP, reinterpret_cast<UINT_PTR>(a4k_acc), L"A4000 CPU Accelerators && RAM (A4000 Range)");
  HMENU cs_ppc_menu = CreateMenu();
  AppendMenuW(cs_ppc_menu, MF_STRING, kIdCsCpu040, L"CyberStorm / GVP 4060 68k CPU: Motorola MC68040");
  AppendMenuW(cs_ppc_menu, MF_STRING | MF_CHECKED, kIdCsCpu060, L"CyberStorm / GVP 4060 68k CPU: Motorola MC68060");
  AppendMenuW(cs_ppc_menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cs_ppc_menu, MF_STRING, kIdPpcMhz150, L"CyberStorm PPC 604e Clock: 150 MHz");
  AppendMenuW(cs_ppc_menu, MF_STRING, kIdPpcMhz180, L"CyberStorm PPC 604e Clock: 180 MHz");
  AppendMenuW(cs_ppc_menu, MF_STRING | MF_CHECKED, kIdPpcMhz200, L"CyberStorm PPC 604e Clock: 200 MHz");
  AppendMenuW(cs_ppc_menu, MF_STRING, kIdPpcMhz233, L"CyberStorm PPC 604e Clock: 233 MHz");
  AppendMenuW(cs_ppc_menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cs_ppc_menu, MF_STRING, kIdCvPpcEnable, L"Phase 5 CyberVision PPC Graphics Card (Permedia 2 8 MB — Mk III / PPC)");
  AppendMenuW(cs_ppc_menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cs_ppc_menu, MF_STRING | MF_CHECKED, kIdAccelScsiEnable, L"Onboard SCSI-II / Ultra Wide SCSI Controller Enabled");
  AppendMenuW(cs_ppc_menu, MF_STRING, kIdScsiHd0Attach, L"Attach SCSI Hard Disk 0 (SCSI ID 0)...");
  AppendMenuW(cs_ppc_menu, MF_STRING, kIdScsiHd0Detach, L"Detach SCSI Hard Disk 0");
  AppendMenuW(cs_ppc_menu, MF_STRING, kIdScsiHd1Attach, L"Attach SCSI Hard Disk 1 (SCSI ID 1)...");
  AppendMenuW(cs_ppc_menu, MF_STRING, kIdScsiHd1Detach, L"Detach SCSI Hard Disk 1");
  AppendMenuW(cs_ppc_menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cs_ppc_menu, MF_STRING, kIdMkScsiHdf20, L"Create New Blank SCSI HDF: 20 MB RDB...");
  AppendMenuW(cs_ppc_menu, MF_STRING, kIdMkScsiHdf40, L"Create New Blank SCSI HDF: 40 MB RDB...");
  AppendMenuW(cs_ppc_menu, MF_STRING, kIdMkScsiHdf80, L"Create New Blank SCSI HDF: 80 MB RDB...");
  AppendMenuW(cs_ppc_menu, MF_STRING, kIdMkScsiHdf160, L"Create New Blank SCSI HDF: 160 MB RDB...");
  AppendMenuW(cs_ppc_menu, MF_STRING, kIdMkScsiHdf500, L"Create New Blank SCSI HDF: 500 MB RDB...");
  AppendMenuW(cs_ppc_menu, MF_SEPARATOR, 0, nullptr);
  HMENU drv_sub = CreateMenu();
  AppendMenuW(drv_sub, MF_STRING, kIdDrvGvp4040, L"Insert GVP G-Force 040 (4040) Install Disk (DF0:)");
  AppendMenuW(drv_sub, MF_STRING, kIdDrvGvp4060, L"Insert GVP 4060 (T-Rex II) Install Disk (DF0:)");
  AppendMenuW(drv_sub, MF_STRING, kIdDrvBlizz4030, L"Insert Phase 5 Blizzard 4030 Support Disk (DF0:)");
  AppendMenuW(drv_sub, MF_STRING, kIdDrvCsMk1, L"Insert Phase 5 CyberStorm Mk I Install Disk (DF0:)");
  AppendMenuW(drv_sub, MF_STRING, kIdDrvCsMk2, L"Insert Phase 5 CyberStorm Mk II Install Disk (DF0:)");
  AppendMenuW(drv_sub, MF_STRING, kIdDrvCsMk3, L"Insert Phase 5 CyberStorm Mk III Install Disk (DF0:)");
  AppendMenuW(drv_sub, MF_STRING, kIdDrvCsPpc, L"Insert Phase 5 CyberStorm PPC (604e) Install Disk (DF0:)");
  AppendMenuW(drv_sub, MF_STRING, kIdDrvCvPpc, L"Insert Phase 5 CyberVision PPC (CyberGraphX) Disk (DF0:)");
  AppendMenuW(drv_sub, MF_STRING, kIdDrvPowerUpUtils, L"Insert PowerUP / WarpUP / PPCLibEmu Utilities & Support Disk (DF0:)");
  AppendMenuW(cs_ppc_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(drv_sub), L"Insert Accelerator / CVPPC Driver Support Disk (drivers/)");
  HMENU man_sub = CreateMenu();
  AppendMenuW(man_sub, MF_STRING, kIdManGvp4040, L"GVP G-Force 040 (4040) Reference Manual");
  AppendMenuW(man_sub, MF_STRING, kIdManGvp4060, L"GVP 4060 (T-Rex II) Reference Manual");
  AppendMenuW(man_sub, MF_STRING, kIdManBlizz4030, L"Phase 5 Blizzard 4030 Reference Manual");
  AppendMenuW(man_sub, MF_STRING, kIdManCsMk1, L"Phase 5 CyberStorm Mk I Reference Manual");
  AppendMenuW(man_sub, MF_STRING, kIdManCsMk2, L"Phase 5 CyberStorm Mk II Reference Manual");
  AppendMenuW(man_sub, MF_STRING, kIdManCsMk3, L"Phase 5 CyberStorm Mk III Reference Manual");
  AppendMenuW(man_sub, MF_STRING, kIdManCsPpc, L"Phase 5 CyberStorm PPC (604e) Reference Manual");
  AppendMenuW(man_sub, MF_STRING, kIdManCvPpc, L"Phase 5 CyberVision PPC Reference Manual");
  AppendMenuW(man_sub, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(man_sub, MF_STRING, kIdManPowerUpGuide, L"PowerUP / WarpUP PowerPC Utilities, Drivers & Instructions Guide");
  AppendMenuW(man_sub, MF_STRING, kIdOpenPowerUpSite, L"Open PowerUP Portal (https://powerup.amigaworld.de/index.php?lang=en&page=13)...");
  AppendMenuW(cs_ppc_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(man_sub), L"Reference Manuals && PowerUP Portal (manuals/)");
  AppendMenuW(side, MF_POPUP, reinterpret_cast<UINT_PTR>(cs_ppc_menu), L"CyberStorm / PPC 604e / CyberVision PPC / SCSI && Manuals");
  HMENU cbm_exp = CreateMenu();
  AppendMenuW(cbm_exp, MF_STRING | MF_CHECKED, kIdCbmScsiNone, L"Commodore Zorro SCSI Controller: None");
  AppendMenuW(cbm_exp, MF_STRING, kIdCbmScsiA2090, L"Commodore A2090 (ST-506 / SCSI Zorro II — A2000 / A3000 / A4000)");
  AppendMenuW(cbm_exp, MF_STRING, kIdCbmScsiA2090A, L"Commodore A2090A (Autoboot ST-506 / SCSI Zorro II — A2000 / A3000 / A4000)");
  AppendMenuW(cbm_exp, MF_STRING, kIdCbmScsiA2090B, L"Commodore A2090B (OEM Autoboot Controller — A2000 Range)");
  AppendMenuW(cbm_exp, MF_STRING, kIdCbmScsiA2091, L"Commodore A2091 (DMAC + WD33C93A SCSI + Fast RAM — A2000 / A3000 / A4000)");
  AppendMenuW(cbm_exp, MF_STRING, kIdCbmScsiA4091, L"Commodore A4091 (Zorro III NCR 53C710 Fast SCSI-2 — A3000 / A4000)");
  AppendMenuW(cbm_exp, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cbm_exp, MF_STRING | MF_CHECKED, kIdA2091Ram0, L"Commodore A2091 Onboard Fast RAM: 0 KB");
  AppendMenuW(cbm_exp, MF_STRING, kIdA2091Ram512, L"Commodore A2091 Onboard Fast RAM: 512 KB");
  AppendMenuW(cbm_exp, MF_STRING, kIdA2091Ram1024, L"Commodore A2091 Onboard Fast RAM: 1 MB");
  AppendMenuW(cbm_exp, MF_STRING, kIdA2091Ram2048, L"Commodore A2091 Onboard Fast RAM: 2 MB");
  AppendMenuW(cbm_exp, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cbm_exp, MF_STRING, kIdA570ScsiEnable, L"Commodore A570 Rear SCSI Interface Module (A570-SCSI)");
  AppendMenuW(cbm_exp, MF_STRING, kIdCdtvScsiEnable, L"Commodore CDTV-SCSI / A570-SCSI Controller (CDTV)");
  AppendMenuW(cbm_exp, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cbm_exp, MF_STRING, kIdA2031Video, L"Commodore A2031 / A2300 Video Slot Composite & RF Encoder (A2000 Range)");
  AppendMenuW(cbm_exp, MF_STRING, kIdA520Modulator, L"Commodore A520 TV / RF Modulator (A500 / A500+ Range)");
  AppendMenuW(cbm_exp, MF_STRING | MF_CHECKED, kIdCd32Fmv, L"Commodore CD32 Full Motion Video (FMV) MPEG-1 Cartridge (CD32)");
  AppendMenuW(cbm_exp, MF_SEPARATOR, 0, nullptr);
  HMENU cbm_drv = CreateMenu();
  AppendMenuW(cbm_drv, MF_STRING, kIdDrvCbmA2090, L"Insert Commodore A2090 Install Disk (DF0:)");
  AppendMenuW(cbm_drv, MF_STRING, kIdDrvCbmA2090A, L"Insert Commodore A2090A Autoboot Install Disk (DF0:)");
  AppendMenuW(cbm_drv, MF_STRING, kIdDrvCbmA2090B, L"Insert Commodore A2090B OEM Autoboot Disk (DF0:)");
  AppendMenuW(cbm_drv, MF_STRING, kIdDrvCbmA2091, L"Insert Commodore A2091 HDTools Install Disk (DF0:)");
  AppendMenuW(cbm_drv, MF_STRING, kIdDrvCbmA4091, L"Insert Commodore A4091 Zorro III SCSI-2 Disk (DF0:)");
  AppendMenuW(cbm_drv, MF_STRING, kIdDrvCbmA570, L"Insert Commodore A570 CD-ROM & SCSI Support Disk (DF0:)");
  AppendMenuW(cbm_drv, MF_STRING, kIdDrvCbmCdtvScsi, L"Insert Commodore CDTV-SCSI Support Disk (DF0:)");
  AppendMenuW(cbm_drv, MF_STRING, kIdDrvCbmCd32Fmv, L"Insert Commodore CD32 FMV Support Disk (DF0:)");
  AppendMenuW(cbm_exp, MF_POPUP, reinterpret_cast<UINT_PTR>(cbm_drv), L"Insert Commodore Expansion Driver Disk (drivers/)");
  HMENU cbm_man = CreateMenu();
  AppendMenuW(cbm_man, MF_STRING, kIdManCbmA2090, L"Commodore A2090 ST-506/SCSI Manual");
  AppendMenuW(cbm_man, MF_STRING, kIdManCbmA2090A, L"Commodore A2090A Autoboot ST-506/SCSI Manual");
  AppendMenuW(cbm_man, MF_STRING, kIdManCbmA2090B, L"Commodore A2090B OEM Autoboot Manual");
  AppendMenuW(cbm_man, MF_STRING, kIdManCbmA2091, L"Commodore A2091 Zorro II SCSI + Fast RAM Manual");
  AppendMenuW(cbm_man, MF_STRING, kIdManCbmA4091, L"Commodore A4091 Zorro III Fast SCSI-2 Manual");
  AppendMenuW(cbm_man, MF_STRING, kIdManCbmA570, L"Commodore A570 CD-ROM & A570-SCSI Manual");
  AppendMenuW(cbm_man, MF_STRING, kIdManCbmCdtvScsi, L"Commodore CDTV-SCSI (A570-SCSI) Manual");
  AppendMenuW(cbm_man, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cbm_man, MF_STRING, kIdManCbmA2031, L"Commodore A2031 / A2300 Video Slot Encoder Manual");
  AppendMenuW(cbm_man, MF_STRING, kIdManCbmA520, L"Commodore A520 TV / RF Modulator Manual");
  AppendMenuW(cbm_man, MF_STRING, kIdManCbmCd32Fmv, L"Commodore CD32 Full Motion Video (FMV) Manual");
  AppendMenuW(cbm_exp, MF_POPUP, reinterpret_cast<UINT_PTR>(cbm_man), L"Commodore Expansion Reference Manuals (manuals/)");
  AppendMenuW(side, MF_POPUP, reinterpret_cast<UINT_PTR>(cbm_exp), L"Commodore SCSI, CD-ROM && Video Encoders (A2090..A4091 / A570 / CDTV-SCSI / A2031 / A520 / FMV)");

  auto build_rtg_submenu = []() -> HMENU {
    HMENU rtg_menu = CreateMenu();
    AppendMenuW(rtg_menu, MF_STRING, kIdVidInputToggle, L"Switch Monitor Display Input (Amiga / RTG / RPi / PC Bridge)");
    AppendMenuW(rtg_menu, MF_STRING | MF_CHECKED, kIdVidInputAuto, L"Monitor Input: Auto (RTG When Graphics Card Active)");
    AppendMenuW(rtg_menu, MF_STRING, kIdVidInputAmiga, L"Monitor Input: Amiga Native (RGB / OCS / ECS / AGA)");
    AppendMenuW(rtg_menu, MF_STRING, kIdVidInputRtg, L"Monitor Input: RTG Graphics Card (SAGA / PiStorm / Picasso96 / CGX / Voodoo)");
    AppendMenuW(rtg_menu, MF_STRING, kIdVidInputRpi, L"Monitor Input: RPi 3 Direct HDMI (PiStorm Settings / SD / Console)");
    AppendMenuW(rtg_menu, MF_STRING, kIdVidInputPcBridge, L"Monitor Input: PC Bridgeboard Display (CGA / VGA Text)");
    AppendMenuW(rtg_menu, MF_STRING, kIdRpiAttachSd, L"PiStorm RPi 3: Attach microSD Card Image (.img)...");
    AppendMenuW(rtg_menu, MF_STRING, kIdRpiEjectSd, L"PiStorm RPi 3: Eject microSD Card");
    AppendMenuW(rtg_menu, MF_STRING, kIdRpiReboot, L"PiStorm RPi 3: Reboot Raspberry Pi");
    AppendMenuW(rtg_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(rtg_menu, MF_STRING | MF_CHECKED, kIdRtgCardNone, L"None (Native Amiga OCS / ECS / AGA Video)");
    AppendMenuW(rtg_menu, MF_SEPARATOR, 0, nullptr);

    // Group 1: Zorro II / Zorro III Auto-Sensing & Accelerator RTG Cards (WinUAE UAEGFX / PiStorm / Vampire / ZZ9500CX / Picasso IV / CyberVision)
    HMENU rtg_z23 = CreateMenu();
    for (int cid : {35, 30, 29, 27, 28, 23, 18, 19, 10, 9, 8, 7, 25, 5}) {
      if (const auto* inf = a500::RtgCard::card_info(cid)) {
        std::wstring lbl = widen(std::string(inf->name) + " (" + inf->chipset + ", " +
                                 std::to_string(inf->default_vram_mb) + " MB)");
        AppendMenuW(rtg_z23, MF_STRING, kIdRtgCardNone + cid, lbl.c_str());
      }
    }
    AppendMenuW(rtg_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(rtg_z23),
                L"Zorro II / Zorro III Auto-Sensing && Accelerator RTG Cards (WinUAE UAEGFX / PiStorm / Vampire SAGA / ZZ9000 / Picasso IV)");

    // Group 2: Zorro II RTG Cards (A1500 / A2000 / A2500 / A3000 / A4000)
    HMENU rtg_z2 = CreateMenu();
    for (int cid : {21, 22, 13, 4, 2, 6, 24, 26}) {
      if (const auto* inf = a500::RtgCard::card_info(cid)) {
        std::wstring lbl = widen(std::string(inf->name) + " (" + inf->chipset + ", " +
                                 std::to_string(inf->default_vram_mb) + " MB)");
        AppendMenuW(rtg_z2, MF_STRING, kIdRtgCardNone + cid, lbl.c_str());
      }
    }
    AppendMenuW(rtg_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(rtg_z2),
                L"Zorro II RTG Cards (A1500 / A2000 / A2500 / A3000 / A4000)");

    // Group 3: Zorro III & CyberStorm Local RTG Cards (A3000 / A4000 Only)
    HMENU rtg_z3 = CreateMenu();
    for (int cid : {17, 20, 14, 12, 11, 1}) {
      if (const auto* inf = a500::RtgCard::card_info(cid)) {
        std::wstring lbl = widen(std::string(inf->name) + " (" + inf->chipset + ", " +
                                 std::to_string(inf->default_vram_mb) + " MB)");
        AppendMenuW(rtg_z3, MF_STRING, kIdRtgCardNone + cid, lbl.c_str());
      }
    }
    AppendMenuW(rtg_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(rtg_z3),
                L"Zorro III && CyberStorm Local RTG Cards (A3000 / A4000 Only)");

    // Group 4: Amiga 1200 & Amiga 600 RTG Cards (AtéoBus / Blizzard PPC / PCMCIA)
    HMENU rtg_a12 = CreateMenu();
    for (int cid : {3, 16, 15}) {
      if (const auto* inf = a500::RtgCard::card_info(cid)) {
        std::wstring lbl = widen(std::string(inf->name) + " (" + inf->bus_desc + ", " +
                                 std::to_string(inf->default_vram_mb) + " MB)");
        AppendMenuW(rtg_a12, MF_STRING, kIdRtgCardNone + cid, lbl.c_str());
      }
    }
    AppendMenuW(rtg_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(rtg_a12),
                L"Amiga 1200 && Amiga 600 RTG Cards (Pixel 64 / BlizzardVision PPC / P-Vision PCMCIA)");

    // Group 5: 3dfx Voodoo PCI Graphics Cards Attached to PCI Expansion Busboards (Prometheus / Mediator / G-REX / Z-3i)
    HMENU rtg_voodoo = CreateMenu();
    for (int cid : {31, 32, 28, 33, 34}) {
      if (const auto* inf = a500::RtgCard::card_info(cid)) {
        std::wstring lbl = widen(std::string(inf->name) + " (" + inf->chipset + ", " +
                                 std::to_string(inf->default_vram_mb) + " MB)");
        AppendMenuW(rtg_voodoo, MF_STRING, kIdRtgCardNone + cid, lbl.c_str());
      }
    }
    AppendMenuW(rtg_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(rtg_voodoo),
                L"3dfx Voodoo PCI Graphics Cards (Voodoo Banshee / Voodoo3 2000 & 3000 / Voodoo4 4500 / Voodoo5 5500)");

    AppendMenuW(rtg_menu, MF_SEPARATOR, 0, nullptr);
    HMENU rtg_vram = CreateMenu();
    AppendMenuW(rtg_vram, MF_STRING | MF_CHECKED, kIdRtgVramDef, L"Card Default VRAM Size");
    AppendMenuW(rtg_vram, MF_STRING, kIdRtgVram1, L"1 MB Video RAM");
    AppendMenuW(rtg_vram, MF_STRING, kIdRtgVram2, L"2 MB Video RAM");
    AppendMenuW(rtg_vram, MF_STRING, kIdRtgVram4, L"4 MB Video RAM");
    AppendMenuW(rtg_vram, MF_STRING, kIdRtgVram8, L"8 MB Video RAM");
    AppendMenuW(rtg_vram, MF_STRING, kIdRtgVram16, L"16 MB Video RAM");
    AppendMenuW(rtg_vram, MF_STRING, kIdRtgVram32, L"32 MB Video RAM (Voodoo 4 4500 VSA-100)");
    AppendMenuW(rtg_vram, MF_STRING, kIdRtgVram64, L"64 MB Video RAM (Voodoo 5 5500 Dual VSA-100 SLI)");
    AppendMenuW(rtg_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(rtg_vram), L"RTG Video RAM (VRAM) Size");

    AppendMenuW(rtg_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(rtg_menu, MF_STRING, kIdRtgInsertDrv0, L"Insert Active RTG Card Driver && Install Disk in DF0:...");
    AppendMenuW(rtg_menu, MF_STRING, kIdRtgInsertDrv1, L"Insert Active RTG Card Driver && Install Disk in DF1:...");
    AppendMenuW(rtg_menu, MF_STRING, kIdRtgMountLhaP2, L"Mount Official Picasso II v1.21 Install Archive (.lha) in DF1:...");
    AppendMenuW(rtg_menu, MF_STRING, kIdRtgMountLhaP4, L"Mount Official Picasso IV v7.4 Flash && Driver Archive (.lha) in DF1:...");
    AppendMenuW(rtg_menu, MF_STRING, kIdRtgMountLhaRet, L"Mount Official MacroSystem Retina v2.3 Driver Archive (.lha) in DF1:...");

    HMENU rtg_all_drv = CreateMenu();
    HMENU rtg_all_man = CreateMenu();
    for (int cid = 1; cid <= a500::RtgCard::kCardCount; ++cid) {
      if (const auto* inf = a500::RtgCard::card_info(cid)) {
        std::wstring dlbl = widen(std::string("Insert ") + inf->name + " Driver Disk (DF0:)");
        std::wstring mlbl = widen(std::string(inf->name) + " (" + inf->manufacturer + ") Manual");
        AppendMenuW(rtg_all_drv, MF_STRING, kIdRtgDrvBase + cid, dlbl.c_str());
        AppendMenuW(rtg_all_man, MF_STRING, kIdRtgManBase + cid, mlbl.c_str());
      }
    }
    AppendMenuW(rtg_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(rtg_all_drv), L"All 26 RTG Driver Install Disks (drivers/)");
    AppendMenuW(rtg_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(rtg_all_man), L"All 26 RTG Reference Manuals (manuals/)");
    AppendMenuW(rtg_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(rtg_menu, MF_STRING, kIdRtgViewManual, L"View Active RTG Card Reference Manual...");
    AppendMenuW(rtg_menu, MF_STRING, kIdRtgViewPdf, L"Open Active RTG Card Official PDF Manual...");
    AppendMenuW(rtg_menu, MF_STRING, kIdRtgOpenFolder, L"Open Downloaded RTG Manuals && Drivers Folder...");
    return rtg_menu;
  };
  AppendMenuW(side, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(side, MF_POPUP, reinterpret_cast<UINT_PTR>(build_rtg_submenu()),
              L"Retargetable Graphics (RTG) Cards (All 26 Cards — Zorro II / Zorro III / A1200 / PCMCIA)");

  auto build_net_submenu = []() -> HMENU {
    HMENU net_menu = CreateMenu();
    AppendMenuW(net_menu, MF_STRING, kIdBsdSocket,
                L"Emulator bsdsocket.library v4.1 (Host TCP/IP Stack — All Models)");
    AppendMenuW(net_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(net_menu, MF_STRING | MF_CHECKED, kIdNetCardNone, L"None (No Network Expansion Card)");
    AppendMenuW(net_menu, MF_SEPARATOR, 0, nullptr);

    // Group 1: Zorro II & Zorro III Network Cards (A1500 / A2000 / A2500 / A3000 / A4000)
    HMENU net_z23 = CreateMenu();
    for (int cid : {30, 2, 12, 13, 26, 28, 29, 27, 8, 3, 6, 16, 19, 22, 25, 1, 5, 14, 17}) {
      if (const auto* inf = a500::NetworkCard::card_info(cid)) {
        std::wstring lbl = widen(std::string(inf->name) + " (" + inf->controller + ", " + inf->sana2_device + ")");
        AppendMenuW(net_z23, MF_STRING, kIdNetCardNone + cid, lbl.c_str());
      }
    }
    AppendMenuW(net_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(net_z23),
                L"Zorro II / Zorro III Network Cards (A1500 / A2000 / A2500 / A3000 / A4000)");

    // Group 2: Amiga 500 / 500+ Side Expansion Network Cards (and Dual A500/Z2 Cards)
    HMENU net_a500 = CreateMenu();
    for (int cid : {30, 4, 9, 10, 15, 18, 20, 23}) {
      if (const auto* inf = a500::NetworkCard::card_info(cid)) {
        std::wstring lbl = widen(std::string(inf->name) + " (" + inf->bus_desc + ", " + inf->sana2_device + ")");
        AppendMenuW(net_a500, MF_STRING, kIdNetCardNone + cid, lbl.c_str());
      }
    }
    AppendMenuW(net_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(net_a500),
                L"Amiga 500 / 500+ Side Expansion Network Cards (A560 / AmigaNet 500 / ANet / QuickNet)");

    // Group 3: Amiga 600 & Amiga 1200 PCMCIA & Trapdoor Network Cards
    HMENU net_a12 = CreateMenu();
    for (int cid : {7, 11, 21, 24}) {
      if (const auto* inf = a500::NetworkCard::card_info(cid)) {
        std::wstring lbl = widen(std::string(inf->name) + " (" + inf->bus_desc + ", " + inf->sana2_device + ")");
        AppendMenuW(net_a12, MF_STRING, kIdNetCardNone + cid, lbl.c_str());
      }
    }
    AppendMenuW(net_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(net_a12),
                L"Amiga 600 / 1200 PCMCIA && Trapdoor Network Cards (AmigaNet / APNet / Nimiq / QuickNet 1200)");

    AppendMenuW(net_menu, MF_SEPARATOR, 0, nullptr);
    HMENU net_opts = CreateMenu();
    AppendMenuW(net_opts, MF_STRING, kIdNetA2065Emu, L"Zeus ConneXion: Commodore A2065 Emulation Jumper (514/112)");
    AppendMenuW(net_opts, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(net_opts, MF_STRING | MF_CHECKED, kIdNetA560Ram0, L"Commodore A560 Onboard RAM: 0 KB");
    AppendMenuW(net_opts, MF_STRING, kIdNetA560Ram512, L"Commodore A560 Onboard RAM: 512 KB");
    AppendMenuW(net_opts, MF_STRING, kIdNetA560Ram1024, L"Commodore A560 Onboard RAM: 1 MB");
    AppendMenuW(net_opts, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(net_opts, MF_STRING | MF_CHECKED, kIdNetQNet1200Ram0, L"RMF QuickNet 1200 SIMM RAM: 0 MB");
    AppendMenuW(net_opts, MF_STRING, kIdNetQNet1200Ram2, L"RMF QuickNet 1200 SIMM RAM: 2 MB");
    AppendMenuW(net_opts, MF_STRING, kIdNetQNet1200Ram4, L"RMF QuickNet 1200 SIMM RAM: 4 MB");
    AppendMenuW(net_opts, MF_STRING, kIdNetQNet1200Ram8, L"RMF QuickNet 1200 SIMM RAM: 8 MB");
    AppendMenuW(net_opts, MF_STRING, kIdNetQNet1200Fpu, L"RMF QuickNet 1200: MC68882 FPU @ 50 MHz");
    AppendMenuW(net_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(net_opts), L"Network Card Variable Options (Jumpers / RAM / FPU)");

    AppendMenuW(net_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(net_menu, MF_STRING, kIdNetInsertDrv0, L"Insert Active Network Card SANA-II Driver Disk in DF0:...");
    AppendMenuW(net_menu, MF_STRING, kIdNetInsertDrv1, L"Insert Active Network Card SANA-II Driver Disk in DF1:...");
    AppendMenuW(net_menu, MF_STRING, kIdNetMountLhaAriadne, L"Mount Official Village Tronic Ariadne v1.50 Archive (.lha) in DF1:...");
    AppendMenuW(net_menu, MF_STRING, kIdNetMountLhaAriadne2, L"Mount Official Village Tronic Ariadne II v43.12 Archive (.lha) in DF1:...");
    AppendMenuW(net_menu, MF_STRING, kIdNetMountLhaQuickNet, L"Mount Official RMF QuickNet SANA-II Library Archive (.lha) in DF1:...");

    HMENU net_all_drv = CreateMenu();
    HMENU net_all_man = CreateMenu();
    for (int cid = 1; cid <= a500::NetworkCard::kCardCount; ++cid) {
      if (const auto* inf = a500::NetworkCard::card_info(cid)) {
        std::wstring dlbl = widen(std::string("Insert ") + inf->name + " Driver Disk (DF0:)");
        std::wstring mlbl = widen(std::string(inf->name) + " (" + inf->manufacturer + ") Manual");
        AppendMenuW(net_all_drv, MF_STRING, kIdNetDrvBase + cid, dlbl.c_str());
        AppendMenuW(net_all_man, MF_STRING, kIdNetManBase + cid, mlbl.c_str());
      }
    }
    AppendMenuW(net_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(net_all_drv), L"All 29 Network Driver Install Disks (drivers/)");
    AppendMenuW(net_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(net_all_man), L"All 29 Network Card Reference Manuals (manuals/)");
    AppendMenuW(net_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(net_menu, MF_STRING, kIdNetViewManual, L"View Active Network Card Reference Manual...");
    AppendMenuW(net_menu, MF_STRING, kIdNetViewPdf, L"Open Active Network Card Official PDF Manual...");
    return net_menu;
  };
  AppendMenuW(side, MF_POPUP, reinterpret_cast<UINT_PTR>(build_net_submenu()),
              L"Networking Cards (All 29 Cards — Ethernet / ARCNET / AppleTalk)");

  auto build_scsi_cards_submenu = []() -> HMENU {
    HMENU sc_menu = CreateMenu();
    AppendMenuW(sc_menu, MF_STRING | MF_CHECKED, kIdScsiCardNone, L"None (Default System Storage Only)");
    AppendMenuW(sc_menu, MF_SEPARATOR, 0, nullptr);

    HMENU sc_z23_ae = CreateMenu();
    HMENU sc_z23_fm = CreateMenu();
    HMENU sc_z23_nz = CreateMenu();
    HMENU sc_a500_ah = CreateMenu();
    HMENU sc_a500_iz = CreateMenu();
    HMENU sc_a1000 = CreateMenu();
    HMENU sc_a600_1200 = CreateMenu();
    HMENU sc_cdtv_any = CreateMenu();

    for (int cid = 1; cid <= a500::StorageCard::kCardCount; ++cid) {
      const auto* inf = a500::StorageCard::card_info(cid);
      if (!inf) continue;
      std::wstring lbl = widen(std::string(inf->manufacturer) + " " + inf->name + " (" +
                               inf->controller + ", " + inf->device_name + ")");
      uint16_t m = inf->compat_mask;
      char c0 = static_cast<char>(std::toupper(static_cast<unsigned char>(inf->manufacturer[0])));
      if (m == 0x1FFu || (m & (a500::StorageCard::kCompatCDTV | a500::StorageCard::kCompatCD32)) != 0) {
        AppendMenuW(sc_cdtv_any, MF_STRING, kIdScsiCardNone + cid, lbl.c_str());
      } else if ((m & (a500::StorageCard::kCompatA600 | a500::StorageCard::kCompatA1200)) != 0) {
        AppendMenuW(sc_a600_1200, MF_STRING, kIdScsiCardNone + cid, lbl.c_str());
      } else if ((m & a500::StorageCard::kCompatA1000) != 0 && (m & a500::StorageCard::kCompatA2000) == 0) {
        AppendMenuW(sc_a1000, MF_STRING, kIdScsiCardNone + cid, lbl.c_str());
      } else if ((m & a500::StorageCard::kCompatA500) != 0 && (m & a500::StorageCard::kCompatA2000) == 0) {
        AppendMenuW((c0 <= 'H') ? sc_a500_ah : sc_a500_iz, MF_STRING, kIdScsiCardNone + cid, lbl.c_str());
      } else {
        AppendMenuW((c0 <= 'E') ? sc_z23_ae : ((c0 <= 'M') ? sc_z23_fm : sc_z23_nz),
                    MF_STRING, kIdScsiCardNone + cid, lbl.c_str());
      }
    }

    AppendMenuW(sc_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sc_z23_ae),
                L"Zorro II / Zorro III Storage Controllers (A — E: 3-State, Alfa Data, BSC, Commodore, DataFlyer, Elbox)");
    AppendMenuW(sc_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sc_z23_fm),
                L"Zorro II / Zorro III Storage Controllers (F — M: GVP Impact, ICD, Individual, Kupke, MacroSystem, MicroBotics)");
    AppendMenuW(sc_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sc_z23_nz),
                L"Zorro II / Zorro III Storage Controllers (N — Z: Nexus, Phase 5 Fastlane, Progressive, Roctec, Supra, Vortex)");
    AppendMenuW(sc_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sc_a500_ah),
                L"Amiga 500 / 500+ Side Storage Controllers (A — H: A590, AlfaPower, Apollo 500, AT-Bus 508, DataFlyer 500, GVP HD8+)");
    AppendMenuW(sc_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sc_a500_iz),
                L"Amiga 500 / 500+ Side Storage Controllers (I — Z: ICD Trifecta, Kupke Golem, M-Tec, SupraDrive 500XP, Trumpcard 500)");
    AppendMenuW(sc_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sc_a1000),
                L"Amiga 1000 Storage Controllers (C-Ltd, CLTD, Comspec SA-1000, DataFlyer 1000, Kronos 1000, SupraDrive 4x4)");
    AppendMenuW(sc_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sc_a600_1200),
                L"Amiga 600 / 1200 PCMCIA, Trapdoor && IDE Controllers (Blizzard SCSI, FastATA, Squirrel, OverDrive, Winner IDE)");
    AppendMenuW(sc_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sc_cdtv_any),
                L"CDTV / CD32 && Universal Storage Adapters (CDTV-SCSI, SCSI-TV, Catweasel, Parallel/Floppy Adapters)");

    AppendMenuW(sc_menu, MF_SEPARATOR, 0, nullptr);
    HMENU sc_ram = CreateMenu();
    AppendMenuW(sc_ram, MF_STRING | MF_CHECKED, kIdScsiCardRam0, L"0 MB Onboard Fast RAM");
    AppendMenuW(sc_ram, MF_STRING, kIdScsiCardRam2, L"2 MB Onboard Fast RAM");
    AppendMenuW(sc_ram, MF_STRING, kIdScsiCardRam4, L"4 MB Onboard Fast RAM");
    AppendMenuW(sc_ram, MF_STRING, kIdScsiCardRam8, L"8 MB Onboard Fast RAM");
    AppendMenuW(sc_menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sc_ram), L"Storage Controller Onboard Fast RAM (0..8 MB)");

    AppendMenuW(sc_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(sc_menu, MF_STRING, kIdScsiCardInsertDrv0, L"Insert Active Storage Card Driver && Install Disk in DF0:...");
    AppendMenuW(sc_menu, MF_STRING, kIdScsiCardInsertDrv1, L"Insert Active Storage Card Driver && Install Disk in DF1:...");
    AppendMenuW(sc_menu, MF_STRING, kIdScsiCardMountPkg, L"Mount / Open Downloaded Official Driver Package...");
    AppendMenuW(sc_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(sc_menu, MF_STRING, kIdScsiCardViewMan, L"View Active Storage Card Reference Manual...");
    AppendMenuW(sc_menu, MF_STRING, kIdScsiCardViewPdf, L"Open Active Storage Card Official PDF Manual...");
    return sc_menu;
  };
  AppendMenuW(side, MF_POPUP, reinterpret_cast<UINT_PTR>(build_scsi_cards_submenu()),
              L"Storage Controllers (All 228 Cards — SCSI / IDE / MFM / Floppy from amiga.resource.cx/dir/scsi)");
  HMENU ports = CreateMenu();
  HMENU p0 = CreateMenu();
  HMENU p1 = CreateMenu();
  add_port(p0, kIdPort0, 0);
  add_port(p1, kIdPort1, 2);
  AppendMenuW(ports, MF_POPUP, reinterpret_cast<UINT_PTR>(p0), L"Port 1 (JOY0)");
  AppendMenuW(ports, MF_POPUP, reinterpret_cast<UINT_PTR>(p1), L"Port 2 (JOY1)");
  HMENU cpu = CreateMenu();
  AppendMenuW(cpu, MF_STRING | MF_CHECKED, kIdCpu7, L"Normal (1x Standard Speed)");
  AppendMenuW(cpu, MF_STRING, kIdCpu14, L"Fast (x2 CPU & System Speed)");
  AppendMenuW(cpu, MF_STRING, kIdCpu28, L"Turbo (x4, without JIT)");
  AppendMenuW(cpu, MF_STRING, kIdCpuJit66, L"JIT, 110 MIPS (68020 and above)");
  AppendMenuW(cpu, MF_STRING, kIdCpuJitMax, L"JIT, as fast as this PC can (68020 and above)");
  AppendMenuW(cpu, MF_SEPARATOR, 0, nullptr);
  HMENU cpu_ovr = CreateMenu();
  AppendMenuW(cpu_ovr, MF_STRING | MF_CHECKED, kIdCpuOvrAuto + 0, L"Auto (Use Machine / Expansion Default)");
  AppendMenuW(cpu_ovr, MF_SEPARATOR, 0, nullptr);
  add_cpu_choices(cpu_ovr);
  AppendMenuW(cpu_ovr, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cpu_ovr, MF_STRING, kIdCpuOvrAuto + 1, L"MC68000 (24-bit Address Bus)");
  AppendMenuW(cpu_ovr, MF_STRING, kIdCpuOvrAuto + 2, L"MC68EC000 (24-bit Embedded 68000)");
  AppendMenuW(cpu_ovr, MF_STRING, kIdCpuOvrAuto + 3, L"MC68010 (VBR, SFC/DFC, MOVES, RTD, Loop Mode)");
  AppendMenuW(cpu_ovr, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cpu_ovr, MF_STRING, kIdCpuOvrAuto + 4, L"MC68EC020 (32-bit Core, 24-bit Address Bus, No MMU)");
  AppendMenuW(cpu_ovr, MF_STRING, kIdCpuOvrAuto + 5, L"MC68020 (Full 32-bit Address Bus, Coprocessor Interface)");
  AppendMenuW(cpu_ovr, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cpu_ovr, MF_STRING, kIdCpuOvrAuto + 6, L"MC68EC030 (32-bit, Access Control Unit AC0/AC1, No Paged MMU)");
  AppendMenuW(cpu_ovr, MF_STRING, kIdCpuOvrAuto + 7, L"MC68030 (32-bit, On-Chip Paged MMU + I/D Cache)");
  AppendMenuW(cpu_ovr, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cpu_ovr, MF_STRING, kIdCpuOvrAuto + 8, L"MC68EC040 (No FPU, Access Control Unit Only)");
  AppendMenuW(cpu_ovr, MF_STRING, kIdCpuOvrAuto + 9, L"MC68LC040 (No FPU, Full On-Chip 68040 Paged MMU)");
  AppendMenuW(cpu_ovr, MF_STRING, kIdCpuOvrAuto + 10, L"MC68040 (Full On-Chip 68040 FPU + Paged MMU)");
  AppendMenuW(cpu_ovr, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cpu_ovr, MF_STRING, kIdCpuOvrAuto + 11, L"MC68EC060 (Superscalar, No FPU, No Paged MMU)");
  AppendMenuW(cpu_ovr, MF_STRING, kIdCpuOvrAuto + 12, L"MC68LC060 (Superscalar, No FPU, Full On-Chip 68060 MMU)");
  AppendMenuW(cpu_ovr, MF_STRING, kIdCpuOvrAuto + 13, L"MC68060 (Superscalar, Full On-Chip 68060 FPU + Paged MMU)");
  AppendMenuW(cpu_ovr, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cpu_ovr, MF_STRING, kIdCpuOvrAuto + 14, L"Apollo Core 68080 (Viper / Vampire: AMMX SIMD + FPU + MMU + D8..D15)");
  AppendMenuW(cpu, MF_POPUP, reinterpret_cast<UINT_PTR>(cpu_ovr), L"CPU Model (68000..68080 Viper, EC / LC)");
  HMENU fpu_ovr = CreateMenu();
  AppendMenuW(fpu_ovr, MF_STRING | MF_CHECKED, kIdFpuOvrAuto + 0, L"Auto (Use Machine / CPU Default)");
  AppendMenuW(fpu_ovr, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(fpu_ovr, MF_STRING, kIdFpuOvrAuto + 1, L"None (No FPU - Trap Line-F)");
  AppendMenuW(fpu_ovr, MF_STRING, kIdFpuOvrAuto + 2, L"MC68881 Coprocessor FPU (28-byte FSAVE Frame)");
  AppendMenuW(fpu_ovr, MF_STRING, kIdFpuOvrAuto + 3, L"MC68882 Coprocessor FPU (60-byte FSAVE Frame)");
  AppendMenuW(fpu_ovr, MF_STRING, kIdFpuOvrAuto + 4, L"Internal 68040 / 68060 / 68080 On-Chip FPU");
  AppendMenuW(cpu, MF_POPUP, reinterpret_cast<UINT_PTR>(fpu_ovr), L"FPU Model (None / 68881 / 68882 / Internal)");
  HMENU mmu_ovr = CreateMenu();
  AppendMenuW(mmu_ovr, MF_STRING | MF_CHECKED, kIdMmuOvrAuto + 0, L"Auto (Use Machine / CPU Default)");
  AppendMenuW(mmu_ovr, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(mmu_ovr, MF_STRING, kIdMmuOvrAuto + 1, L"None (No MMU)");
  AppendMenuW(mmu_ovr, MF_STRING, kIdMmuOvrAuto + 2, L"MC68451 Segment MMU (32 Descriptors for 68000 / 68010)");
  AppendMenuW(mmu_ovr, MF_STRING, kIdMmuOvrAuto + 3, L"MC68851 / 68551 PMMU Coprocessor (for 68020)");
  AppendMenuW(mmu_ovr, MF_STRING, kIdMmuOvrAuto + 4, L"MC68461 Memory Management Controller (512-Entry Hardware TLB)");
  AppendMenuW(mmu_ovr, MF_STRING, kIdMmuOvrAuto + 5, L"Internal 68030 / 68040 / 68060 / 68080 On-Chip Paged MMU");
  AppendMenuW(cpu, MF_POPUP, reinterpret_cast<UINT_PTR>(mmu_ovr), L"MMU Model (None / 68451 / 68851 / 68461 / Internal)");
  AppendMenuW(cpu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cpu, MF_STRING, kIdOpenAsmIde, L"680x0 Assembler IDE, Disassembler && Machine Code Monitor...");
  AppendMenuW(cpu, MF_STRING, kIdEnterDebugger, L"Enter 680x0 Live Debugger (Step / Breakpoints / Hex Viewer)...");
  AppendMenuW(cpu, MF_STRING, kIdChipsetInspector, L"Running System Monitor...");
  HMENU roms = CreateMenu();
  AppendMenuW(roms, MF_STRING, kIdRomA1000Boot, L"A1000 Bootstrap ROM (8 KB, WCS loader)");
  AppendMenuW(roms, MF_STRING, kIdRomKick11, L"Kickstart 1.1 (32.34, A1000 PAL)");
  AppendMenuW(roms, MF_STRING, kIdRomKick12, L"Kickstart 1.2 (33.180, A500 / A1000)");
  AppendMenuW(roms, MF_STRING, kIdRomKick13, L"Kickstart 1.3 (34.5, A500 / A1000)");
  AppendMenuW(roms, MF_STRING, kIdRomKick204, L"Kickstart 2.04 (37.175, A500+ / A3000)");
  AppendMenuW(roms, MF_STRING, kIdRomKick205, L"Kickstart 2.05 (37.350, A600 / A600HD)");
  AppendMenuW(roms, MF_STRING, kIdRomKick30_A1200, L"Kickstart 3.0 (39.106, A1200)");
  AppendMenuW(roms, MF_STRING, kIdRomKick31, L"Kickstart 3.1 (40.68, A600)");
  AppendMenuW(roms, MF_STRING, kIdRomKick31_A1200, L"Kickstart 3.1 (40.68, A1200 / A1200HD)");
  AppendMenuW(roms, MF_STRING, kIdRomKick31_A3000, L"Kickstart 3.1 (40.68, A3000 / A3000T)");
  AppendMenuW(roms, MF_STRING, kIdRomKick30_A4000, L"Kickstart 3.0 (39.106, A4000)");
  AppendMenuW(roms, MF_STRING, kIdRomKick31_A4000, L"Kickstart 3.1 (40.68, A4000/030 / A4000/040)");
  AppendMenuW(roms, MF_STRING, kIdRomKick31_A4000T, L"Kickstart 3.1 (40.70, A4000T Tower)");
  AppendMenuW(roms, MF_STRING, kIdRomKick32_Walker, L"Kickstart 3.2 (43.1, 10.3.96 — Amiga Walker [PROTOTYPE], CRC32 261339F8)");
  AppendMenuW(roms, MF_SEPARATOR, 0, nullptr);
  const wchar_t* rom_names[5] = {L"Kickstart", L"Extended", L"HD8+ boot", L"A530 boot", L"PC286 BIOS"};
  for (int i = 0; i < 5; ++i) {
    wchar_t a[64], b[64];
    wsprintfW(a, L"%s...", rom_names[i]);
    wsprintfW(b, L"%s: use built-in", rom_names[i]);
    AppendMenuW(roms, MF_STRING, kIdRomSet + i, a);
    if (i >= 2) AppendMenuW(roms, MF_STRING, kIdRomBuilt + i, b);  // Kickstart and extended ROMs always come from a file
  }
  HMENU tools = CreateMenu();
  AppendMenuW(tools, MF_STRING, kIdOpenAsmIde, L"680x0 Assembler IDE, Disassembler, Machine Code Monitor && Live Debugger...");
  AppendMenuW(tools, MF_STRING, kIdEnterDebugger, L"Enter 680x0 Live Debugger (Pause && Step at Current PC)...");
  AppendMenuW(tools, MF_STRING, kIdChipsetInspector, L"Running System Monitor (with Enter Debugger Option)...");
  AppendMenuW(tools, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(tools, MF_STRING, kIdOpenBookshelf, L"Books && Manuals Bookshelf (Local Library && Search)...");
  AppendMenuW(tools, MF_STRING, kIdOpenOnlineBooksSearch, L"Search && Download Books / Manuals Online (Docs/)...");
  AppendMenuW(tools, MF_STRING, kIdOpenSwSearch, L"Software Search && Download (Aminet / Archives)...");
  AppendMenuW(tools, MF_STRING, kIdOpenDocsFolder, L"Open Downloaded Docs/ Folder in Explorer...");
  AppendMenuW(tools, MF_STRING, kIdOpenManualsFolder, L"Open Included manuals/ Folder in Explorer...");
  AppendMenuW(tools, MF_STRING, kIdOpenDeveloperFolder, L"Open developer/ Folder (NDK SDKs 1.3–3.9, RKM Manuals && Abacus Books)...");
  HMENU ndk_sub = CreateMenu();
  AppendMenuW(ndk_sub, MF_STRING, kIdMountNdkBase + 0, L"AmigaOS NDK 1.2 / 1.3 SDK Disk (Kickstart V33/V34 Includes, FDs, Autodocs) -> DF0:");
  AppendMenuW(ndk_sub, MF_STRING, kIdMountNdkBase + 1, L"AmigaOS NDK 2.04 / 2.1 SDK Disk (Kickstart V36/V37/V38 GadTools, ASL, Utility) -> DF0:");
  AppendMenuW(ndk_sub, MF_STRING, kIdMountNdkBase + 2, L"AmigaOS NDK 3.0 SDK Disk (Kickstart V39 AGA, DataTypes, AmigaGuide, BOOPSI) -> DF0:");
  AppendMenuW(ndk_sub, MF_STRING, kIdMountNdkBase + 3, L"AmigaOS NDK 3.1 && CD32 SDK Disk (Kickstart V40 LowLevel, NonVolatile, RTG, AHI) -> DF0:");
  AppendMenuW(ndk_sub, MF_STRING, kIdMountNdkBase + 4, L"AmigaOS NDK 3.5 / 3.9 SDK Disk (V44/V45 ReAction GUI, NSD64/TD64, PowerPC) -> DF0:");
  AppendMenuW(tools, MF_POPUP, reinterpret_cast<UINT_PTR>(ndk_sub), L"Mount AmigaOS Native Developer Kit (NDK 1.3–3.9) SDK Disk in DF0:");
  AppendMenuW(tools, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(tools, MF_STRING, kIdMkAdf, L"Create Disk Image  OFS 3.5\" Disc Blank (880 KB)...");
  AppendMenuW(tools, MF_STRING, kIdMkAdfFfs, L"Create Disk Image  FFS 3.5\" Disc Blank (880 KB)...");
  AppendMenuW(tools, MF_STRING, kIdMkAdfHdFfs, L"Create Disk Image  HD 1.4 FFS Floppy Blank (1.76 MB)...");
  AppendMenuW(tools, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(tools, MF_STRING, kIdMkHdf, L"Create Disk Image  20 MB RDB HDF...");
  AppendMenuW(tools, MF_STRING, kIdMkHdf2, L"Create Secondary 20 MB RDB HDF (DH1, 600HD)...");
  AppendMenuW(tools, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(tools, MF_STRING, kIdPfsMountDisk, L"Mount PFS3 File System (pfs3aio) Install Disk in DF0:...");
  AppendMenuW(tools, MF_STRING, kIdPfsMountFullLha, L"Mount Full PFS3 v5.3 Distribution (.LHA in DF1:)...");
  AppendMenuW(tools, MF_STRING, kIdPfsMountSalvLha, L"Mount PFS-Salv v2 Recovery Utility (.LHA in DF1:)...");
  AppendMenuW(tools, MF_STRING, kIdPfsViewManual, L"PFS3 File System Self-Install Guide (HDToolBox)...");
  AppendMenuW(tools, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(tools, MF_STRING, kIdCoffinMountAdf0, L"Mount Apollo Vampire CoffinOS R65 (68080 SAGA) Install Disk in DF0:...");
  AppendMenuW(tools, MF_STRING, kIdCoffinAttachHd, L"Attach Apollo Vampire CoffinOS R65 Pre-Installed 40 MB Hard Drive (DH0:)...");
  AppendMenuW(tools, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(tools, MF_STRING, kIdAmigaHostFolderAttach, L"Attach Host Folder as AmigaOS Hard Drive (DH1:/HostShared)...");
  AppendMenuW(tools, MF_STRING, kIdAmigaHostFolderDetach, L"Detach AmigaOS Host Folder Hard Drive");
  AppendMenuW(tools, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(tools, MF_STRING, kIdBridgeOpenConsole, L"Open PC / Second-Processor Bridgeboard Console (FreeDOS C: / Host D: / CD E:)...");
  AppendMenuW(tools, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(tools, MF_STRING, kIdHdRestoreDefault, L"Restore Default Hard Drive (From Backup)...");
  HMENU hds = CreateMenu();
  AppendMenuW(hds, MF_STRING, kIdRebootFromDf0, L"Reboot HD Model from DF0: (Keep Hard Drives Attached)");
  AppendMenuW(hds, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(hds, MF_STRING, kIdHdTurbo, L"Turbo Hard Drive (Max Load Speed)");
  AppendMenuW(hds, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(hds, MF_STRING, kIdHdAttach + 0, L"Attach HD0 (GVP SCSI ID 0)...");
  AppendMenuW(hds, MF_STRING, kIdHdDetach + 0, L"Detach HD0");
  AppendMenuW(hds, MF_STRING, kIdHdRo + 0, L"HD0 read-only");
  AppendMenuW(hds, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(hds, MF_STRING, kIdHdAttach + 1, L"Attach HD1 (IDE Slave - 600HD)...");
  AppendMenuW(hds, MF_STRING, kIdHdDetach + 1, L"Detach HD1");
  AppendMenuW(hds, MF_STRING, kIdHdRo + 1, L"HD1 read-only");
  AppendMenuW(hds, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(hds, MF_STRING, kIdAmigaHostFolderAttach, L"Attach Host Folder as AmigaOS Hard Drive (DH1:/HostShared)...");
  AppendMenuW(hds, MF_STRING, kIdOpenSharedFolder, L"Open the shared folder (PC: on the Amiga)");
  AppendMenuW(hds, MF_STRING, kIdAmigaHostFolderDetach, L"Detach AmigaOS Host Folder Hard Drive");
  AppendMenuW(hds, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(hds, MF_STRING, kIdBridgePcHdFreedos, L"PC Bridgeboard C: Reset / Use 20 MB FreeDOS Hard Drive");
  AppendMenuW(hds, MF_STRING, kIdBridgePcHdC, L"PC Bridgeboard C: Browse Custom PC Hard Drive Image (.img/.hdf)...");
  AppendMenuW(hds, MF_STRING, kIdBridgePcHostD, L"PC Bridgeboard D: Select 2nd Hard Drive Host Transfer Folder...");
  AppendMenuW(hds, MF_STRING, kIdBridgePcCdromE, L"PC Bridgeboard E: Share Emulated Attached CD-ROM Drive");
  AppendMenuW(hds, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(hds, MF_STRING, kIdPfsMountDisk, L"Mount PFS3 File System (pfs3aio) Install Disk in DF0:...");
  AppendMenuW(hds, MF_STRING, kIdPfsMountFullLha, L"Mount Full PFS3 v5.3 Distribution (.LHA in DF1:)...");
  AppendMenuW(hds, MF_STRING, kIdPfsViewManual, L"PFS3 File System Self-Install Guide (HDToolBox)...");
  AppendMenuW(hds, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(hds, MF_STRING, kIdCoffinMountAdf0, L"Mount Apollo Vampire CoffinOS R65 (68080 SAGA) Install Disk in DF0:...");
  AppendMenuW(hds, MF_STRING, kIdCoffinAttachHd, L"Attach Apollo Vampire CoffinOS R65 Pre-Installed 40 MB Hard Drive (DH0:)...");
  AppendMenuW(hds, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(hds, MF_STRING, kIdHdRestoreDefault, L"Restore Default Hard Drive (From Backup)...");
  AppendMenuW(hds, MF_STRING, kIdHdInfo, L"Drive info...");
  HMENU cdrom = CreateMenu();
  AppendMenuW(cdrom, MF_STRING, kIdCdEnabled, L"CD-ROM Drive Enabled (SCSI ID 2)");
  AppendMenuW(cdrom, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cdrom, MF_STRING, kIdCdInsert, L"Insert ISO / CUE CD-ROM...");
  AppendMenuW(cdrom, MF_STRING, kIdCdEject, L"Eject CD-ROM");
  AppendMenuW(cdrom, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cdrom, MF_STRING, kIdCdInfo, L"CD-ROM Drive Info...");
  HMENU printer = CreateMenu();
  AppendMenuW(printer, MF_STRING | MF_CHECKED, kIdPrnOn, L"Printer enabled (Centronics Parallel Port)");
  AppendMenuW(printer, MF_STRING | MF_CHECKED, kIdPrnPdfDialog, L"Save Printer Output to PDF (File Dialog on Print)");
  AppendMenuW(printer, MF_STRING, kIdPrnSaveNow, L"Flush / Save Active Print Job to PDF Now...");
  AppendMenuW(printer, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(printer, MF_STRING, kIdPrnModelBase + 0, L"PostScript / Auto-Detect Laser Printer (PDF)");
  AppendMenuW(printer, MF_SEPARATOR, 0, nullptr);
  HMENU prn_epson = CreateMenu();
  AppendMenuW(prn_epson, MF_STRING, kIdPrnModelBase + 1, L"Epson 9-Pin Black && White (FX-80 / LX-800, ESC/P -> PDF)");
  AppendMenuW(prn_epson, MF_STRING, kIdPrnModelBase + 2, L"Epson 9-Pin Colour (JX-80 / EX-800 / LX-850 4-Band Ribbon, ESC/P -> PDF)");
  AppendMenuW(prn_epson, MF_STRING, kIdPrnModelBase + 3, L"Epson 24-Pin Black && White (LQ-850 / LQ-570, ESC/P2 -> PDF)");
  AppendMenuW(prn_epson, MF_STRING, kIdPrnModelBase + 4, L"Epson 24-Pin Colour (LQ-860 / LQ-1060 / LQ-2550 4-Band Ribbon, ESC/P2 -> PDF)");
  AppendMenuW(printer, MF_POPUP, reinterpret_cast<UINT_PTR>(prn_epson), L"Epson 9-Pin && 24-Pin Dot-Matrix Printers (B&&W / Colour -> PDF)");
  HMENU prn_hp500 = CreateMenu();
  AppendMenuW(prn_hp500, MF_STRING, kIdPrnModelBase + 5, L"HP DeskJet 500 / 510 / 520 Black && White Inkjet (300 DPI PCL 3 -> PDF)");
  AppendMenuW(prn_hp500, MF_STRING, kIdPrnModelBase + 6, L"HP DeskJet 500C / 540C Colour Inkjet (3-Plane CMY 300 DPI PCL 3 -> PDF)");
  AppendMenuW(prn_hp500, MF_STRING, kIdPrnModelBase + 7, L"HP DeskJet 550C / 560C Colour Inkjet (4-Plane KCMY True Black 300 DPI PCL 3 -> PDF)");
  AppendMenuW(printer, MF_POPUP, reinterpret_cast<UINT_PTR>(prn_hp500), L"HP DeskJet 500 Range Inkjet Printers (B&&W / Colour -> PDF)");
  HMENU prn_star = CreateMenu();
  AppendMenuW(prn_star, MF_STRING, kIdPrnModelBase + 8, L"Star 9-Pin Black && White (NL-10 / LC-10 / NX-1000, Star/ESC/P -> PDF)");
  AppendMenuW(prn_star, MF_STRING, kIdPrnModelBase + 9, L"Star 9-Pin Colour (LC-10 Colour / NX-1000 Rainbow 4-Band Ribbon -> PDF)");
  AppendMenuW(prn_star, MF_STRING, kIdPrnModelBase + 10, L"Star 24-Pin Black && White (LC-24-10 / LC-24-200 / NB24-10, Star/ESC/P2 -> PDF)");
  AppendMenuW(prn_star, MF_STRING, kIdPrnModelBase + 11, L"Star 24-Pin Colour (LC-24-200 Colour / XB-24-10 / XB-24-200 4-Band Ribbon -> PDF)");
  AppendMenuW(printer, MF_POPUP, reinterpret_cast<UINT_PTR>(prn_star), L"Star Micronics 9-Pin && 24-Pin Printers (B&&W / Colour -> PDF)");
  HMENU prn_canon = CreateMenu();
  AppendMenuW(prn_canon, MF_STRING, kIdPrnModelBase + 12, L"Canon BJ-10 / BJ-10e / BJ-10ex / BJ-20 Bubble Jet (360x360 DPI 64-Nozzle -> PDF)");
  AppendMenuW(prn_canon, MF_STRING, kIdPrnModelBase + 13, L"Canon BJ-200 / BJ-200e / BJ-200ex Bubble Jet (360x360 DPI High-Speed -> PDF)");
  AppendMenuW(printer, MF_POPUP, reinterpret_cast<UINT_PTR>(prn_canon), L"Canon BJ-10 && BJ-200 Bubble Jet Printers (360 DPI -> PDF)");
  AppendMenuW(printer, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(printer, MF_STRING, kIdPrnFolder, L"Output folder...");
  AppendMenuW(printer, MF_STRING, kIdPrnLast, L"Last job / Active printer status...");
  CheckMenuRadioItem(printer, kIdPrnModelBase, kIdPrnModelLast,
                     kIdPrnModelBase + std::clamp(g_cfg.printer_model, 0, a500::PrintSpool::kModelCount - 1),
                     MF_BYCOMMAND);
  HMENU view = CreateMenu();
  for (int i = 0; i < kViewResCount; ++i) {
    UINT flags = MF_STRING | (i == kDefaultViewResIdx ? MF_CHECKED : 0);
    AppendMenuW(view, flags, kIdViewResBase + i, kViewRes[i].label);
  }
  AppendMenuW(view, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(view, MF_STRING, kIdVidInputToggle, L"Switch Monitor Display Input (Amiga / RTG / RPi / PC Bridge)");
  AppendMenuW(view, MF_STRING | MF_CHECKED, kIdVidInputAuto, L"Monitor Input: Auto (RTG When Graphics Card Active)");
  AppendMenuW(view, MF_STRING, kIdVidInputAmiga, L"Monitor Input: Amiga Native (RGB / OCS / ECS / AGA)");
  AppendMenuW(view, MF_STRING, kIdVidInputRtg, L"Monitor Input: RTG Graphics Card (SAGA / PiStorm / Picasso96 / CGX / Voodoo)");
  AppendMenuW(view, MF_STRING, kIdVidInputRpi, L"Monitor Input: RPi 3 Direct HDMI (PiStorm Settings / SD / Console)");
  AppendMenuW(view, MF_STRING, kIdVidInputPcBridge, L"Monitor Input: PC Bridgeboard Display (CGA / VGA Text)");
  AppendMenuW(view, MF_STRING, kIdRpiAttachSd, L"PiStorm RPi 3: Attach microSD Card Image (.img)...");
  AppendMenuW(view, MF_STRING, kIdRpiEjectSd, L"PiStorm RPi 3: Eject microSD Card");
  AppendMenuW(view, MF_STRING, kIdRpiReboot, L"PiStorm RPi 3: Reboot Raspberry Pi");
  AppendMenuW(view, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(view, MF_STRING, kIdBezel1084, L"Commodore 1084 Monitor Bezel");
  AppendMenuW(view, MF_STRING | MF_CHECKED, kIdStatusBar, L"Status bar");
  AppendMenuW(opt, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(opt, MF_STRING, kIdBsdSocket, L"bsdsocket.library v4.1 (Host TCP/IP Network Bridge — All Models)");
  AppendMenuW(opt, MF_STRING, kIdOpenExpansionsWindow, L"Expansions Manager (Current Model Pop-Out Window)...");
  AppendMenuW(opt, MF_POPUP, reinterpret_cast<UINT_PTR>(side), L"All Expansions Reference Submenu");

  HMENU chipset = CreateMenu();
  HMENU cs_presets = CreateMenu();
  AppendMenuW(cs_presets, MF_STRING, kIdChipsetPresetAuto, L"Automatic (Authentic Default for Selected Amiga Model)");
  AppendMenuW(cs_presets, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cs_presets, MF_STRING, kIdChipsetPresetA1000Early, L"1985 Early A1000 OCS (8361 Agnus 512KB + 8362R5 No-EHB Denise + 8364R4 Paula)");
  AppendMenuW(cs_presets, MF_STRING, kIdChipsetPresetOcsPal, L"1987 Standard OCS PAL (8371 Fat Agnus 512KB + 8362R8 EHB Denise + 8364R7 Paula)");
  AppendMenuW(cs_presets, MF_STRING, kIdChipsetPresetOcsNtsc, L"1987 Standard OCS NTSC (8370 Fat Agnus 512KB + 8362R8 EHB Denise + 8364R7 Paula)");
  AppendMenuW(cs_presets, MF_STRING, kIdChipsetPresetEcs1M, L"1990 ECS 1MB (8372A Fat Agnus 1MB + 8373R3 Super Denise + 8364R7 Paula)");
  AppendMenuW(cs_presets, MF_STRING, kIdChipsetPresetEcs2M, L"1991 Full ECS 2MB (8375 Super Agnus 2MB + 8373R4 Super Denise + 8364R7 Paula)");
  AppendMenuW(cs_presets, MF_STRING, kIdChipsetPresetAga, L"1992 Full AGA 2MB (8374 Alice 2MB + 4203 Lisa 24-Bit + 8364R7 PLCC Paula)");
  AppendMenuW(cs_presets, MF_STRING, kIdChipsetPresetSaga, L"Apollo SAGA Core (Alice 2MB + SAGA Isabel Video + Arne 16-Bit 8-Ch Audio)");
  AppendMenuW(chipset, MF_POPUP, reinterpret_cast<UINT_PTR>(cs_presets), L"Chipset Architecture Presets");
  AppendMenuW(chipset, MF_SEPARATOR, 0, nullptr);

  HMENU cs_agnus = CreateMenu();
  AppendMenuW(cs_agnus, MF_STRING, kIdAgnusBase + 0, L"Auto (Authentic Model Default)");
  AppendMenuW(cs_agnus, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cs_agnus, MF_STRING, kIdAgnusBase + 1, L"MOS 8361R3 Thin Agnus (48-Pin DIP, OCS NTSC, 512 KB Chip DMA, VPOSR=$10)");
  AppendMenuW(cs_agnus, MF_STRING, kIdAgnusBase + 2, L"MOS 8367R0 Thin Agnus (48-Pin DIP, OCS PAL, 512 KB Chip DMA, VPOSR=$00)");
  AppendMenuW(cs_agnus, MF_STRING, kIdAgnusBase + 3, L"MOS 8370R3 Fat Agnus (84-Pin PLCC, OCS NTSC, 512 KB Chip DMA, VPOSR=$10)");
  AppendMenuW(cs_agnus, MF_STRING, kIdAgnusBase + 4, L"MOS 8371R1 Fat Agnus (84-Pin PLCC, OCS PAL, 512 KB Chip DMA, VPOSR=$00)");
  AppendMenuW(cs_agnus, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cs_agnus, MF_STRING, kIdAgnusBase + 5, L"MOS 8372AR4 Fat Agnus (ECS 1 MB PAL/NTSC Switchable, PAL Mode, VPOSR=$20)");
  AppendMenuW(cs_agnus, MF_STRING, kIdAgnusBase + 6, L"MOS 8372AR4 Fat Agnus (ECS 1 MB PAL/NTSC Switchable, NTSC Mode, VPOSR=$30)");
  AppendMenuW(cs_agnus, MF_STRING, kIdAgnusBase + 7, L"CSG 8372AB / 8372B Fat Agnus (A3000 ECS 2 MB Chip DMA, VPOSR=$21/$31)");
  AppendMenuW(cs_agnus, MF_STRING, kIdAgnusBase + 8, L"CSG 8375R0 Super Agnus (318069-10/16 ECS 2 MB PAL, VPOSR=$22)");
  AppendMenuW(cs_agnus, MF_STRING, kIdAgnusBase + 9, L"CSG 8375R2 Super Agnus (318069-11/17 ECS 2 MB NTSC, VPOSR=$32)");
  AppendMenuW(cs_agnus, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cs_agnus, MF_STRING, kIdAgnusBase + 10, L"CSG 8374R3 Alice (391010-01 AGA 2 MB PAL, 32-Bit Chip DMA, VPOSR=$23)");
  AppendMenuW(cs_agnus, MF_STRING, kIdAgnusBase + 11, L"CSG 8374R4 Alice (391010-02 AGA 2 MB NTSC, 32-Bit Chip DMA, VPOSR=$33)");
  AppendMenuW(chipset, MF_POPUP, reinterpret_cast<UINT_PTR>(cs_agnus), L"Agnus / Fat Agnus / Super Agnus / Alice (DMA && Chip RAM Address Generator)");

  HMENU cs_denise = CreateMenu();
  AppendMenuW(cs_denise, MF_STRING, kIdDeniseBase + 0, L"Auto (Authentic Model Default)");
  AppendMenuW(cs_denise, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cs_denise, MF_STRING, kIdDeniseBase + 1, L"MOS 8362R5 Early OCS Denise (1985 Early A1000 — No EHB 64-Color Mode, DENISEID=$FFFF)");
  AppendMenuW(cs_denise, MF_STRING, kIdDeniseBase + 2, L"MOS 8362R8 Standard OCS Denise (A500 / A2000 / CDTV — Full EHB + HAM6, DENISEID=$FFFF)");
  AppendMenuW(cs_denise, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cs_denise, MF_STRING, kIdDeniseBase + 3, L"MOS 8373R3 Early ECS Super Denise (A3000 Proto — Productivity / SuperHires, DENISEID=$FFEC)");
  AppendMenuW(cs_denise, MF_STRING, kIdDeniseBase + 4, L"CSG 8373R4 Production ECS Super Denise (A500+ / A600 / A3000 — DENISEID=$FFFC)");
  AppendMenuW(cs_denise, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cs_denise, MF_STRING, kIdDeniseBase + 5, L"CSG 4203 / 391227-01 AGA Lisa (A1200 / A4000 / CD32 — 24-Bit RGB / HAM8 / 64px Sprites, LISAID=$00F8)");
  AppendMenuW(cs_denise, MF_STRING, kIdDeniseBase + 6, L"Apollo SAGA Isabel Core (Vampire V4 — Enhanced AGA + TrueColor Chunky Modes)");
  AppendMenuW(chipset, MF_POPUP, reinterpret_cast<UINT_PTR>(cs_denise), L"Denise / Super Denise / Lisa (Video Display Encoder)");

  HMENU cs_paula = CreateMenu();
  AppendMenuW(cs_paula, MF_STRING, kIdPaulaBase + 0, L"Auto (Authentic Model Default)");
  AppendMenuW(cs_paula, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cs_paula, MF_STRING, kIdPaulaBase + 1, L"MOS 8364R4 Early Paula (48-Pin DIP — A1000 / Early A2000A, 250 kbit/s DD Floppy)");
  AppendMenuW(cs_paula, MF_STRING, kIdPaulaBase + 2, L"MOS 8364R7 Standard DIP Paula (48-Pin DIP — A500 / A500+ / A2000 / A3000 / CDTV, DD+HD Floppy)");
  AppendMenuW(cs_paula, MF_STRING, kIdPaulaBase + 3, L"CSG 8364R7 PLCC Paula (52-Pin PLCC 391077-01 — A600 / A1200 / A4000 / CD32)");
  AppendMenuW(cs_paula, MF_STRING, kIdPaulaBase + 4, L"Apollo Arne SAGA Audio Engine (8/16-Bit 8-Channel Stereo PCM + Standard Paula 8364)");
  AppendMenuW(chipset, MF_POPUP, reinterpret_cast<UINT_PTR>(cs_paula), L"Paula (4-Channel DMA Audio, Floppy Disk && Serial UART)");

  HMENU cs_gary = CreateMenu();
  AppendMenuW(cs_gary, MF_STRING, kIdGaryBase + 0, L"Auto (Authentic Model Default)");
  AppendMenuW(cs_gary, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cs_gary, MF_STRING, kIdGaryBase + 1, L"Discrete PAL Glue Logic (A1000 / A2000A — Pre-Gary Address Decoder)");
  AppendMenuW(cs_gary, MF_STRING, kIdGaryBase + 2, L"MOS 5719 Standard Gary (A500 / A500+ / A2000B / CDTV — 16-Bit Bus && Slow RAM Control)");
  AppendMenuW(cs_gary, MF_STRING, kIdGaryBase + 3, L"CSG 390540-02 Fat Gary (A3000 / A4000 — 32-Bit CPU Bus Decode, Bus Timeout / BERR)");
  AppendMenuW(cs_gary, MF_STRING, kIdGaryBase + 4, L"CSG 4101R0 Gayle Rev 13 (A600 — IDE + PCMCIA v2 Controller, GAYLEID=$D0)");
  AppendMenuW(cs_gary, MF_STRING, kIdGaryBase + 5, L"CSG 391155-02 Gayle Rev 14 (A1200 — IDE + PCMCIA v2 Controller, GAYLEID=$E0)");
  AppendMenuW(cs_gary, MF_STRING, kIdGaryBase + 6, L"CSG 391563-01 Akiko (CD32 — Hardware Chunky-to-Planar C2P + CD-ROM DMA + NVRAM, ID=$C0CACAFE)");
  AppendMenuW(cs_gary, MF_STRING, kIdGaryBase + 7, L"CSG 391424-02 AA-GAYLE-R5 + Toni XC4013 FPGA ($01000000) + C&T F82C735 Super I/O (Amiga Walker [PROTOTYPE])");
  AppendMenuW(chipset, MF_POPUP, reinterpret_cast<UINT_PTR>(cs_gary), L"System Logic: Gary / Fat Gary / Gayle / Akiko / Toni FPGA");

  HMENU cs_ramsey = CreateMenu();
  AppendMenuW(cs_ramsey, MF_STRING, kIdRamseyBase + 0, L"Auto (Authentic Model Default)");
  AppendMenuW(cs_ramsey, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cs_ramsey, MF_STRING, kIdRamseyBase + 1, L"CSG 390541-04 Ramsey Rev 4 (A3000 — 32-Bit Motherboard Fast RAM Controller, ID=$0D)");
  AppendMenuW(cs_ramsey, MF_STRING, kIdRamseyBase + 2, L"CSG 390541-07 Ramsey Rev 7 (Late A3000 / A3000T / A4000 — Burst/Page Mode Controller, ID=$0F)");
  AppendMenuW(chipset, MF_POPUP, reinterpret_cast<UINT_PTR>(cs_ramsey), L"Ramsey 32-Bit Motherboard RAM Controller (A3000 / A4000)");

  HMENU cs_dmac = CreateMenu();
  AppendMenuW(cs_dmac, MF_STRING, kIdDmacBase + 0, L"Auto (Authentic Model Default)");
  AppendMenuW(cs_dmac, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cs_dmac, MF_STRING, kIdDmacBase + 1, L"CSG 390563-01 DMAC Rev 1 (A2091 / A590 / CDTV — 16-Bit Zorro II SCSI DMA)");
  AppendMenuW(cs_dmac, MF_STRING, kIdDmacBase + 2, L"CSG 390537-02 Super DMAC Rev 2 (A3000 — 32-Bit Motherboard WD33C93A SCSI DMA, ID=$02)");
  AppendMenuW(cs_dmac, MF_STRING, kIdDmacBase + 3, L"CSG 390537-04 Super DMAC Rev 4 (A3000T — Enhanced 32-Bit SCSI DMA + Ramsey Sync, ID=$04)");
  AppendMenuW(chipset, MF_POPUP, reinterpret_cast<UINT_PTR>(cs_dmac), L"DMAC / Super DMAC SCSI DMA Controller");

  HMENU cs_buster = CreateMenu();
  AppendMenuW(cs_buster, MF_STRING, kIdBusterBase + 0, L"Auto (Authentic Model Default)");
  AppendMenuW(cs_buster, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(cs_buster, MF_STRING, kIdBusterBase + 1, L"MOS 5721 Zorro II Buster (A2000 — 16-Bit Zorro II Bus Arbiter)");
  AppendMenuW(cs_buster, MF_STRING, kIdBusterBase + 2, L"CSG 390539-07 Super Buster Rev 7 (Early A3000 — Zorro III PIO Only, No Z3 Bus Master DMA)");
  AppendMenuW(cs_buster, MF_STRING, kIdBusterBase + 3, L"CSG 390539-09 Super Buster Rev 9 (Late A3000 / Early A4000 — Single Zorro III Bus Master DMA)");
  AppendMenuW(cs_buster, MF_STRING, kIdBusterBase + 4, L"CSG 390539-11 Super Buster Rev 11 (A4000 / A4000T — Full Zorro III Bus Master DMA)");
  AppendMenuW(chipset, MF_POPUP, reinterpret_cast<UINT_PTR>(cs_buster), L"Buster / Super Buster Zorro II/III Bus Arbiter");

  AppendMenuW(chipset, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(chipset, MF_STRING, kIdChipsetInspector, L"Running System Monitor (Chipset, Memory, AutoConfig && Enter Debugger)...");
  AppendMenuW(chipset, MF_STRING, kIdOpenAsmIde, L"680x0 Assembler IDE, Disassembler && Live Debugger...");

  AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(file), L"File");
  AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(emu), L"Emulation");
  AppendMenuW(bar, MF_STRING, kIdOpenModelCarousel, L"Model");
  AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(opt), L"Machine");
  AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(chipset), L"Chipset");
  AppendMenuW(bar, MF_STRING, kIdOpenExpansionsWindow, L"Expansions");
  AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(video), L"Video Output");
  AppendMenuW(bar, MF_STRING, kIdOpenDisksWindow, L"Disks");
  AppendMenuW(bar, MF_STRING, kIdOpenSwSearch, L"Software");
  AppendMenuW(bar, MF_STRING, kIdOpenBookshelf, L"Books && Manuals");
  AppendMenuW(bar, MF_STRING, kIdOpenAsmIde, L"680x0 IDE && Debugger");
  AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(hds), L"Hard Drives");
  AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(cdrom), L"CD-ROM");
  AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(tools), L"Tools");
  AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(roms), L"ROMs");
  AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(cpu), L"CPU");
  AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(ports), L"Input");
  AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(printer), L"Printer");
  AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(view), L"View");
  return bar;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
  g_cfg.a1000 = false;
  g_cfg.a500_plus = false;
  g_cfg.a600 = false;
  g_cfg.slow_ram = false;
  g_cfg.side = 2;
  g_cfg.a4000 = 2;
  g_cfg.aaa = true;
  g_cfg.cpu64 = true;
  g_cfg.cpu_mhz = a500::Config::kJit66;
  g_cfg.cpu_override = 13;
  g_cfg.a4000_ram_mb = 16;
  g_cfg.aaa_chip_mb = 16;
  g_cfg.aaa_fast_mb = 4096;
  g_cfg.z3_ram_mb = 4096;
  g_cfg.scsi_card = 0;
  g_cfg.commodore_scsi_ctrl = 5;
  g_cfg.a2090 = true;
  g_cfg.hd_floppy = true;
  g_cfg.kickstart = first_asset({"media/kick31_a4000_beta.rom", "roms/kick31_a4000.rom", "kick31_a4000.rom", "roms/kick.rom"});
  if (g_cfg.kickstart.empty()) g_cfg.kickstart = resolve_asset("media/kick31_a4000_beta.rom");
  g_cfg.ext_rom.clear();
  g_cfg.boot_rom = resolve_asset("roms/guru/gururomgvp.bin");
  g_cfg.a530_rom = resolve_asset("roms/guru/gururomgvp.bin");
  g_cfg.scsi_hd0 = find_workbench_disk();
  g_cfg.df0 = g_cfg.scsi_hd0.empty() ? resolve_asset("media/wb31_install.adf") : std::string();
  g_cfg.df0_enabled = true;
  g_cfg.df1.clear();
  g_cfg.hdf.clear();
  g_cfg.gvp_ram_mb = 0;
  g_cfg.ntsc = false;
  const bool has_snap_on_boot = std::filesystem::exists(widen(default_snapshot_path())) ||
                                std::filesystem::exists(exe_dir() / "snapshots" / "default_startup.a500snap");
  // The machine looks for roms/a4091.rom and others from the current folder, which is another
  // one when a shortcut starts the emulator.
  if (std::error_code ec; std::filesystem::exists(exe_dir() / "roms", ec)) std::filesystem::current_path(exe_dir(), ec);
  load_roms();
  if (!has_snap_on_boot) {
    g_cfg.ntsc = false;  // Default to PAL for all models on startup unless snapshot saved
  }
  const auto is_file = [](const std::string& path) {
    std::error_code ec;
    return !path.empty() && std::filesystem::is_regular_file(widen(path), ec);
  };
  for (auto* place : {&g_cfg.hdf, &g_cfg.scsi_hd0}) offer_disk_repair(*place);
  // Saved settings can name a Workbench disk that is not there, such as the .hdf of an .hdz.
  if (g_cfg.aaa && g_cfg.a4000 != 0 && g_cfg.hdf.empty() && !is_file(g_cfg.scsi_hd0)) {
    if (const std::string disk = find_workbench_disk(); !disk.empty()) {
      g_cfg.scsi_hd0 = disk;
      offer_disk_repair(g_cfg.scsi_hd0);
    }
  }
  if (g_cfg.aaa && g_cfg.hdf.empty() && !g_cfg.scsi_hd0.empty() && g_cfg.commodore_scsi_ctrl == 5 && first_asset({"roms/a4091.rom"}).empty()) {
    MessageBoxW(nullptr,
                L"The file roms\\a4091.rom is missing. Without it the Amiga cannot start from a SCSI hard disk.\n\n"
                L"The disk is now used on IDE, where only the first 4 GB work. To use all of it, copy a4091.rom into the "
                L"roms folder, start again and attach the disk under SCSI Hard Disk.",
                L"Hard disks", MB_OK | MB_ICONWARNING);
    std::swap(g_cfg.hdf, g_cfg.scsi_hd0);
  }
  check_kickstart_has_workbench(nullptr, true);
  a500::settle_hard_disks(g_cfg);  // earlier versions could save the same disk twice
  rebuild();
  // With a ROM and a hard disk the Amiga boots at once; otherwise the start screen waits.
  const bool boot_now = is_file(g_cfg.kickstart) && (is_file(g_cfg.scsi_hd0) || is_file(g_cfg.hdf)) &&
                        g_mac->hd_image_error().empty();
  ask_for_steady_timing();
  g_audio.start();

  HICON h_icon_big = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                                   GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0));
  HICON h_icon_sm = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                                  GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
  if (!h_icon_big) h_icon_big = LoadIconW(inst, MAKEINTRESOURCEW(101));

  WNDCLASSW wc{};
  wc.lpfnWndProc = wnd_proc;
  wc.hInstance = inst;
  wc.hIcon = h_icon_big;
  wc.lpszClassName = L"A500Emu";
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
  RegisterClassW(&wc);
  INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_BAR_CLASSES};
  InitCommonControlsEx(&icc);
  a500::load_video_settings(ini_path("a500.ini"), g_video);
  if (!has_snap_on_boot) {
    g_video.bezel = true;  // Ensure Commodore 1084 monitor bezel is displayed on startup unless snapshot saved
  }
  g_startup_screen = !boot_now;
  g_startup_t0_ms = GetTickCount64();
  g_menu = make_menu();
  check_ram_menu();
  check_video_menu();
  // Default client area: 4:3 CRT display (960 x 720) + 34 px status bar.
  constexpr int kInitViewW = kViewRes[kDefaultViewResIdx].w;
  constexpr int kInitViewH = kViewRes[kDefaultViewResIdx].h;
  constexpr int kInitClientH = kInitViewH + 34;
  RECT wr{0, 0, kInitViewW, kInitClientH};
  AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, TRUE);
  g_hwnd = CreateWindowW(L"A500Emu", machine_title(g_cfg),
                         WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT,
                         CW_USEDEFAULT, wr.right - wr.left, wr.bottom - wr.top, nullptr, g_menu, inst, nullptr);
  if (h_icon_big) SendMessageW(g_hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(h_icon_big));
  if (h_icon_sm) SendMessageW(g_hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(h_icon_sm));
  apply_view_resolution(g_hwnd, kInitViewW, kInitViewH);
  DragAcceptFiles(g_hwnd, TRUE);
  sync_storage_menus();
  QueryPerformanceFrequency(&g_qpc_freq);
  QueryPerformanceCounter(&g_qpc_last);
  SetTimer(g_hwnd, 1, 10, nullptr);
  ShowWindow(g_hwnd, show);
  if (g_startup_screen) a500::splash::play_mac_startup_chime();
  MSG msg{};
  ULONGLONG last_paint_ms = GetTickCount64();
  for (;;) {
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      if (msg.message == WM_QUIT) return 0;
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
    if (!g_startup_screen && g_mac && !g_paused && g_mac->turbo_io_active()) {
      ULONGLONG slice_start = GetTickCount64();
      do {
        flush_mouse_delta();
        g_mac->run_frame();
        // Frames go by faster than they sound, so take one whenever the queue has room.
        if (g_audio.hungry()) g_audio.submit(g_mac->audio_stereo(), g_mac->audio_sample_rate());
        if (g_mac->debug_bp_hit()) {
          a500::asmide::notify_emulation_step();
          break;
        }
      } while (g_mac && !g_paused && g_mac->turbo_io_active() && (GetTickCount64() - slice_start) < 12);
      QueryPerformanceCounter(&g_qpc_last);
      g_frame_accum = 0.0;
      ULONGLONG now = GetTickCount64();
      if (g_mac && (now - last_paint_ms >= 16 || !g_mac->turbo_io_active())) {
        last_paint_ms = now;
        InvalidateRect(g_hwnd, nullptr, FALSE);
        sync_disks_window();
        UpdateWindow(g_hwnd);
      }
    } else if (g_mac && !g_paused) {
      step_realtime_emulation(g_hwnd);
      MsgWaitForMultipleObjects(0, nullptr, FALSE, 2, QS_ALLINPUT);
    } else {
      BOOL r = GetMessageW(&msg, nullptr, 0, 0);
      if (r <= 0) break;
      TranslateMessage(&msg);
      DispatchMessageW(&msg);
    }
  }
  return 0;
}

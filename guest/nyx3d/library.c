/* The library: materials that are ready to be laid on. A scene only holds those that it uses. */
#include "n3d.h"

struct Lib {
  const char *name;
  u32 base, rgb, rgb3;
  u8 spec, shine, mirror, clear; /* how sharp the highlight is, how bright; 0..100 */
  short bend;
  u8 fog, col;
  float ca, cb;
  u8 bum;
  signed char bump;
  float ba, bb;
  u8 glow, glow_b;
  u16 flags;
};
#define NO_C HC_NONE, 1, 0
#define NO_B HB_NONE, 0, 1, 0.5f
#define DARK 0, 0, 0
#define OWN (1 << 15) /* the colour of the object stays */
#define ALONG 1, 0     /* mirror, clear: a bit of shine, not clear */

static const struct Lib basics[] = {
    {"Matt", 0, 0, 0, 0, 0, 0, 0, 100, 0, NO_C, NO_B, 0, 0, OWN},
    {"Satin", 0, 0, 0, 25, 35, 0, 0, 100, 0, NO_C, NO_B, 0, 0, OWN},
    {"Plastic", 0, 0, 0, 55, 70, 0, 0, 100, 0, NO_C, NO_B, 0, 0, OWN},
    {"Polished", 0, 0, 0, 80, 90, 15, 0, 100, 0, NO_C, NO_B, 0, 0, OWN},
    {"Lacquer", 0, 0, 0, 92, 100, 22, 0, 100, 0, NO_C, NO_B, 0, 0, OWN},
    {"Coloured Glass", 0, 0, 0, 90, 100, 12, 75, 150, 10, NO_C, NO_B, 0, 0, OWN},
    {"Mirror", 0xF4F6F8, 0, 0, 98, 100, 96, 0, 100, 0, NO_C, NO_B, 0, 0, 0},
    {"Chalk", 0xF2F0EA, 0, 0, 0, 0, 0, 0, 100, 0, NO_C, HB_ROUGH, 15, 20, 0.5f, 0, 0, 0},
    {"Blackboard", 0x243830, 0x5A6C64, 0, 5, 5, 0, 0, 100, 0, HC_RUST, 1.5f, 0.42f, NO_B, 0, 0, 0},
    {"Shadow", 0x060608, 0, 0, 0, 0, 0, 0, 100, 0, NO_C, NO_B, 0, 0, 0},
};
static const struct Lib metals[] = {
    {"Chromium", 0xD8DCE6, 0, 0, 92, 100, 85, 0, 100, 0, NO_C, NO_B, 0, 0, 0},
    {"Polished Gold", 0xF0B038, 0, 0, 75, 95, 55, 0, 100, 0, NO_C, NO_B, 0, 0, 0},
    {"Old Gold", 0xB8862C, 0x5C4010, 0x3A280C, 45, 60, 22, 0, 100, 0, HC_RUST, 1.5f, 0.45f, HB_LUMPS, 18, 4, 0.5f, 0, 0, 0},
    {"White Gold", 0xE8DCC0, 0, 0, 80, 95, 55, 0, 100, 0, NO_C, NO_B, 0, 0, 0},
    {"Silver", 0xE6E6E4, 0, 0, 80, 100, 65, 0, 100, 0, NO_C, NO_B, 0, 0, 0},
    {"Tarnished Silver", 0xC8C4BC, 0x5A544C, 0x2C2824, 50, 55, 28, 0, 100, 0, HC_RUST, 1.2f, 0.47f, NO_B, 0, 0, 0},
    {"Platinum", 0xD0D2D0, 0, 0, 70, 90, 48, 0, 100, 0, NO_C, NO_B, 0, 0, 0},
    {"Bright Copper", 0xD87C4C, 0, 0, 70, 90, 45, 0, 100, 0, NO_C, NO_B, 0, 0, 0},
    {"Verdigris", 0x8C5A3C, 0x58A088, 0x80C4AC, 25, 30, 5, 0, 100, 0, HC_RUST, 1.3f, 0.58f, HB_LUMPS, 25, 5, 0.5f, 0, 0, 0},
    {"Brass", 0xD8B050, 0, 0, 70, 88, 42, 0, 100, 0, NO_C, NO_B, 0, 0, 0},
    {"Brushed Brass", 0xD0A848, 0xA07828, 0, 40, 60, 22, 0, 100, 0, HC_GRAIN, 3, 0.8f, HB_GRAIN, 30, 3, 0.5f, 0, 0, 0},
    {"Bronze", 0x9C6C38, 0x5C3C1C, 0x3C2812, 50, 65, 22, 0, 100, 0, HC_RUST, 1, 0.45f, NO_B, 0, 0, 0},
    {"Steel", 0xA8AEB6, 0, 0, 75, 90, 45, 0, 100, 0, NO_C, NO_B, 0, 0, 0},
    {"Brushed Steel", 0xB4B8BC, 0x888C92, 0, 40, 65, 22, 0, 100, 0, HC_GRAIN, 3, 0.8f, HB_GRAIN, 30, 3, 0.5f, 0, 0, 0},
    {"Blued Steel", 0x2C3C5C, 0x4C3C68, 0x203048, 80, 90, 38, 0, 100, 0, HC_CLOUDS, 1.5f, 0.45f, NO_B, 0, 0, 0},
    {"Gun Metal", 0x3C4044, 0, 0, 60, 70, 20, 0, 100, 0, NO_C, NO_B, 0, 0, 0},
    {"Aluminium", 0xC8CCD0, 0, 0, 50, 75, 30, 0, 100, 0, NO_C, HB_GRAIN, 12, 2, 0.5f, 0, 0, 0},
    {"Titanium", 0x8C8880, 0, 0, 45, 65, 25, 0, 100, 0, NO_C, NO_B, 0, 0, 0},
    {"Cast Iron", 0x3A3A3C, 0x26262A, 0, 20, 30, 3, 0, 100, 0, HC_GRANITE, 2, 0.5f, HB_LUMPS, 45, 7, 0.5f, 0, 0, 0},
    {"Wrought Iron", 0x2C2C30, 0, 0, 35, 45, 8, 0, 100, 0, NO_C, HB_HAMMER, 60, 4, 0.5f, 0, 0, 0},
    {"Lead", 0x6C7078, 0x50545C, 0, 15, 30, 4, 0, 100, 0, HC_CLOUDS, 2, 0.45f, NO_B, 0, 0, 0},
    {"Pewter", 0x9C9A94, 0, 0, 30, 55, 15, 0, 100, 0, NO_C, HB_LUMPS, 12, 3, 0.5f, 0, 0, 0},
    {"Hammered Copper", 0xC87040, 0, 0, 60, 85, 32, 0, 100, 0, NO_C, HB_HAMMER, 70, 5, 0.5f, 0, 0, 0},
    {"Hammered Silver", 0xD8D8D8, 0, 0, 70, 95, 45, 0, 100, 0, NO_C, HB_HAMMER, 60, 6, 0.5f, 0, 0, 0},
    {"Rusty Iron", 0x6C6460, 0x8C4418, 0x542408, 20, 25, 2, 0, 100, 0, HC_RUST, 1.5f, 0.56f, HB_LUMPS, 50, 6, 0.5f, 0, 0, 0},
    {"Rust", 0x9C4C1C, 0x6C2C0C, 0xC07030, 0, 0, 0, 0, 100, 0, HC_RUST, 2.5f, 0.5f, HB_LUMPS, 70, 8, 0.5f, 0, 0, 0},
    {"Galvanized", 0xB0B8C0, 0x98A0AC, 0x98A0AC, 45, 60, 14, 0, 100, 0, HC_MOSAIC, 5, 0, NO_B, 0, 0, 0},
    {"Chequer Plate", 0xA0A4A8, 0, 0, 50, 70, 22, 0, 100, 0, NO_C, HB_WEAVE, 50, 5, 0.5f, 0, 0, 0},
    {"Corrugated Iron", 0x9CA4A8, 0x8C5028, 0x6C3818, 35, 45, 8, 0, 100, 0, HC_RUST, 1, 0.42f, HB_RIBS, 90, 4, 0.5f, 0, 0, 0},
};
static const struct Lib glasses[] = {
    {"Clear Glass", 0xFFFFFF, 0, 0, 92, 100, 10, 94, 150, 0, NO_C, NO_B, 0, 0, 0},
    {"Window Glass", 0xE8F4F0, 0, 0, 92, 100, 14, 92, 102, 0, NO_C, NO_B, 0, 0, 0},
    {"Lead Crystal", 0xFFFFFF, 0, 0, 97, 100, 18, 92, 190, 0, NO_C, NO_B, 0, 0, 0},
    {"Bottle Green", 0x3C8C4C, 0, 0, 88, 100, 12, 80, 150, 15, NO_C, NO_B, 0, 0, 0},
    {"Amber Glass", 0xD88818, 0, 0, 88, 100, 12, 80, 150, 15, NO_C, NO_B, 0, 0, 0},
    {"Cobalt Glass", 0x2038B0, 0, 0, 90, 100, 14, 78, 150, 15, NO_C, NO_B, 0, 0, 0},
    {"Ruby Glass", 0xC01828, 0, 0, 90, 100, 14, 78, 150, 15, NO_C, NO_B, 0, 0, 0},
    {"Smoked Glass", 0x504840, 0, 0, 88, 95, 16, 65, 105, 40, NO_C, NO_B, 0, 0, 0},
    {"Frosted Glass", 0xF0F8F8, 0, 0, 25, 40, 3, 65, 115, 10, NO_C, HB_ROUGH, 50, 40, 0.5f, 0, 0, 0},
    {"Ribbed Glass", 0xF0F8F4, 0, 0, 90, 100, 12, 88, 130, 0, NO_C, HB_RIBS, 60, 6, 0.5f, 0, 0, 0},
    {"Hammered Glass", 0xF4FCFC, 0, 0, 90, 100, 12, 88, 130, 0, NO_C, HB_HAMMER, 45, 5, 0.5f, 0, 0, 0},
    {"Milk Glass", 0xF6F4EE, 0, 0, 85, 90, 10, 12, 130, 60, NO_C, NO_B, 0, 0, 0},
    {"Stained Glass", 0xC03020, 0x2850C0, 0x181818, 80, 80, 6, 60, 105, 10, HC_MOSAIC, 2.5f, 0.07f, HB_PATTERN, 40, 1, 0.5f, 0, 0, 0},
    {"Soap Bubble", 0xF8F0FF, 0xC0E8FF, 0xFFC8E8, 90, 90, 20, 93, 100, 0, HC_STRATA, 1.2f, 1, NO_B, 0, 0, 0},
    {"Perspex", 0xE0F0FF, 0, 0, 80, 90, 8, 88, 149, 0, NO_C, NO_B, 0, 0, 0},
};
static const struct Lib gems[] = {
    {"Brilliant", 0xFFFFFF, 0, 0, 97, 100, 20, 92, 242, 0, NO_C, NO_B, 0, 0, 0},
    {"Ruby", 0xD01030, 0, 0, 95, 100, 18, 72, 177, 15, NO_C, NO_B, 0, 0, 0},
    {"Sapphire", 0x1838C8, 0, 0, 95, 100, 18, 72, 177, 15, NO_C, NO_B, 0, 0, 0},
    {"Emerald", 0x10A050, 0x0C7038, 0, 92, 100, 15, 65, 158, 20, HC_VEINS, 1.5f, 0.2f, NO_B, 0, 0, 0},
    {"Topaz", 0xF0B040, 0, 0, 95, 100, 16, 80, 162, 8, NO_C, NO_B, 0, 0, 0},
    {"Amethyst", 0x8838C0, 0xC090E0, 0, 93, 100, 15, 72, 155, 12, HC_CLOUDS, 1, 0.5f, NO_B, 0, 0, 0},
    {"Aquamarine", 0x80D8E0, 0, 0, 94, 100, 14, 85, 158, 5, NO_C, NO_B, 0, 0, 0},
    {"Rose Quartz", 0xF0B8C0, 0xFFE8EC, 0, 85, 90, 10, 50, 155, 40, HC_CLOUDS, 1.3f, 0.45f, NO_B, 0, 0, 0},
    {"Opal", 0xE8ECF0, 0x70D0C0, 0xF080A0, 80, 90, 12, 25, 145, 50, HC_CAMO, 3, 0.5f, NO_B, 0, 0, 0},
    {"Jade", 0x50986C, 0x80C090, 0x306848, 75, 75, 8, 10, 160, 60, HC_CAMO, 0.8f, 0.5f, NO_B, 0, 0, 0},
    {"Turquoise", 0x38B0B0, 0x3C3020, 0x6C5838, 65, 65, 5, 0, 100, 0, HC_VEINS, 2, 0.08f, NO_B, 0, 0, 0},
    {"Lapis Lazuli", 0x1C3898, 0x5878C8, 0xD8B040, 65, 65, 6, 0, 100, 0, HC_GRANITE, 1.2f, 0.45f, NO_B, 0, 0, 0},
    {"Malachite", 0x107048, 0x58C090, 0x08402C, 75, 75, 8, 0, 100, 0, HC_STRATA, 2.2f, 1.4f, NO_B, 0, 0, 0},
    {"Tiger Eye", 0x8C5418, 0xE0A838, 0x40240C, 80, 85, 12, 0, 100, 0, HC_STRATA, 3, 0.35f, NO_B, 0, 0, 0},
    {"Agate", 0xB86848, 0xF0D8C0, 0x6C2C20, 80, 80, 10, 0, 100, 0, HC_STRATA, 2.5f, 1, NO_B, 0, 0, 0},
    {"Onyx", 0x101014, 0xE8E4E0, 0x383838, 90, 90, 18, 0, 100, 0, HC_VEINS, 0.8f, 0.05f, NO_B, 0, 0, 0},
    {"Amber", 0xE89018, 0xA85808, 0x683000, 88, 90, 10, 55, 154, 30, HC_CLOUDS, 1.5f, 0.52f, NO_B, 0, 0, 0},
    {"Pearl", 0xF4ECE4, 0xE8D8E4, 0xD8ECE8, 70, 80, 14, 0, 100, 0, HC_CAMO, 0.9f, 0.5f, NO_B, 0, 0, 0},
    {"Mother of Pearl", 0xE8E8E4, 0xB8E0D8, 0xF0C0D8, 75, 90, 20, 0, 100, 0, HC_STRATA, 2, 1.8f, HB_LUMPS, 12, 3, 0.5f, 0, 0, 0},
    {"Coral", 0xF06850, 0xF8A890, 0, 20, 25, 0, 0, 100, 0, HC_CELLS, 6, 0, HB_CELLS, 60, 6, 0.5f, 0, 0, 0},
};
static const struct Lib stones[] = {
    {"White Marble", 0xF0EEEA, 0x8C94A0, 0xB8BCC4, 82, 70, 10, 0, 100, 0, HC_VEINS, 0.9f, 0.16f, NO_B, 0, 0, 0},
    {"Black Marble", 0x1A1A20, 0xD8D8D8, 0x707078, 85, 80, 14, 0, 100, 0, HC_VEINS, 1, 0.07f, NO_B, 0, 0, 0},
    {"Green Marble", 0x1C4C3C, 0xA8D0B8, 0x3C7C60, 84, 75, 12, 0, 100, 0, HC_VEINS, 1.2f, 0.14f, NO_B, 0, 0, 0},
    {"Rose Marble", 0xE0B0A4, 0x9C5850, 0xF4DCD4, 82, 70, 10, 0, 100, 0, HC_VEINS, 1, 0.2f, NO_B, 0, 0, 0},
    {"Golden Marble", 0xE8D4A8, 0x9C6C28, 0xC8A060, 82, 70, 10, 0, 100, 0, HC_VEINS, 1, 0.18f, NO_B, 0, 0, 0},
    {"Blue Marble", 0x38588C, 0xC8DCF0, 0x183058, 84, 75, 12, 0, 100, 0, HC_VEINS, 0.9f, 0.18f, NO_B, 0, 0, 0},
    {"Grey Granite", 0xA8A6A2, 0x58565A, 0xE8E6E2, 70, 60, 7, 0, 100, 0, HC_GRANITE, 2, 0.5f, NO_B, 0, 0, 0},
    {"Pink Granite", 0xC89080, 0x6C5050, 0xF0E0D8, 70, 60, 7, 0, 100, 0, HC_GRANITE, 2, 0.5f, NO_B, 0, 0, 0},
    {"Black Granite", 0x202024, 0x08080A, 0x90949C, 85, 80, 14, 0, 100, 0, HC_GRANITE, 2.5f, 0.5f, NO_B, 0, 0, 0},
    {"Red Granite", 0x8C3830, 0x2C1818, 0xC89088, 75, 65, 9, 0, 100, 0, HC_GRANITE, 2, 0.5f, NO_B, 0, 0, 0},
    {"Sandstone", 0xD0A870, 0xB07C48, 0xE8CC9C, 0, 0, 0, 0, 100, 0, HC_STRATA, 2, 0.4f, HB_LUMPS, 30, 9, 0.5f, 0, 0, 0},
    {"Limestone", 0xD8D0BC, 0xB8AE98, 0xA09680, 5, 5, 0, 0, 100, 0, HC_GRANITE, 1.3f, 0.4f, HB_LUMPS, 35, 6, 0.5f, 0, 0, 0},
    {"Travertine", 0xE0D0B0, 0xC0A478, 0x8C7048, 50, 40, 3, 0, 100, 0, HC_STRATA, 1.8f, 0.6f, HB_LUMPS, 15, 6, 0.5f, 0, 0, 0},
    {"Slate", 0x485058, 0x384048, 0x606870, 25, 25, 1, 0, 100, 0, HC_STRATA, 5, 0.3f, HB_LUMPS, 40, 3, 0.5f, 0, 0, 0},
    {"Basalt", 0x38383C, 0x242428, 0x505054, 10, 10, 0, 0, 100, 0, HC_GRANITE, 3, 0.5f, HB_CELLS, 30, 7, 0.5f, 0, 0, 0},
    {"Lava Rock", 0x2C2826, 0x181412, 0x502418, 5, 8, 0, 0, 100, 0, HC_CELLS, 5, 0.3f, HB_CELLS, 90, 5, 0.5f, 0, 0, 0},
    {"Obsidian", 0x0C0C10, 0, 0, 92, 95, 20, 0, 100, 0, NO_C, HB_LUMPS, 10, 1.2f, 0.5f, 0, 0, 0},
    {"Pumice", 0xC0BCB4, 0x8C8880, 0xA8A49C, 0, 0, 0, 0, 100, 0, HC_CELLS, 8, 0.2f, HB_CELLS, -80, 8, 0.5f, 0, 0, 0},
    {"Mossy Rock", 0x7C7870, 0x4C7028, 0x688C34, 0, 0, 0, 0, 100, 0, HC_RUST, 1.2f, 0.52f, HB_LUMPS, 70, 2.5f, 0.5f, 0, 0, 0},
    {"Cracked Rock", 0x8C7C6C, 0x2C241C, 0, 0, 0, 0, 0, 100, 0, HC_CRACKS, 1.5f, 0.06f, HB_CRACKS, 60, 1.5f, 0.08f, 0, 0, 0},
    {"Pebbles", 0xB0A898, 0x3C3830, 0x6C7078, 30, 30, 0, 0, 100, 0, HC_CELLS, 4, 0.8f, HB_CELLS, 90, 4, 0.5f, 0, 0, 0},
    {"Terrazzo", 0xE0DCD4, 0xA85840, 0x485868, 75, 65, 7, 0, 100, 0, HC_GRANITE, 1.2f, 0.28f, NO_B, 0, 0, 0},
};
static const struct Lib masonry[] = {
    {"Red Bricks", 0xA84830, 0xC8C0B0, 0, 5, 5, 0, 0, 100, 0, HC_BRICK, 2, 0, HB_BRICK, 50, 2, 0.5f, 0, 0, MF_BOX},
    {"Yellow Bricks", 0xD0A860, 0xB0A898, 0, 5, 5, 0, 0, 100, 0, HC_BRICK, 2, 0, HB_BRICK, 50, 2, 0.5f, 0, 0, MF_BOX},
    {"White Bricks", 0xE8E4DC, 0xC0BCB4, 0, 20, 20, 0, 0, 100, 0, HC_BRICK, 2, 0, HB_BRICK, 50, 2, 0.5f, 0, 0, MF_BOX},
    {"Stone Blocks", 0x9C968A, 0x5C584E, 0, 0, 0, 0, 0, 100, 0, HC_BRICK, 0.8f, 0, HB_BRICK, 60, 0.8f, 1, 0, 0, MF_BOX},
    {"Castle Wall", 0x888478, 0x4C483E, 0x6C6858, 0, 0, 0, 0, 100, 0, HC_CRACKS, 1.6f, 0.1f, HB_CRACKS, 70, 1.6f, 0.25f, 0, 0, 0},
    {"Cobblestones", 0x787880, 0x302E2C, 0x989490, 20, 20, 0, 0, 100, 0, HC_CELLS, 3, 0.6f, HB_CELLS, 95, 3, 0.5f, 0, 0, 0},
    {"Concrete", 0xA8A8A4, 0x90908C, 0x787874, 0, 0, 0, 0, 100, 0, HC_GRANITE, 1.2f, 0.45f, HB_LUMPS, 20, 9, 0.5f, 0, 0, 0},
    {"Plaster", 0xECE8DE, 0, 0, 0, 0, 0, 0, 100, 0, NO_C, HB_LUMPS, 25, 6, 0.5f, 0, 0, 0},
    {"Stucco", 0xE0C8A0, 0, 0, 0, 0, 0, 0, 100, 0, NO_C, HB_LUMPS, 90, 9, 0.5f, 0, 0, 0},
    {"Asphalt", 0x38383A, 0x202022, 0x707070, 10, 10, 0, 0, 100, 0, HC_GRANITE, 4, 0.5f, HB_LUMPS, 50, 18, 0.5f, 0, 0, 0},
    {"Terracotta", 0xC0683C, 0xA85430, 0, 10, 12, 0, 0, 100, 0, HC_CLOUDS, 2, 0.45f, HB_ROUGH, 15, 25, 0.5f, 0, 0, 0},
    {"White Tiles", 0xF0F2F4, 0x8C9094, 0xF0F2F4, 88, 90, 14, 0, 100, 0, HC_TILES, 3, 0.06f, HB_TILES, 50, 3, 0.06f, 0, 0, 0},
    {"Blue Tiles", 0x3878B0, 0xE0E4E8, 0x4C90C8, 88, 90, 14, 0, 100, 0, HC_TILES, 3, 0.06f, HB_TILES, 50, 3, 0.06f, 0, 0, 0},
    {"Chess Tiles", 0xF0ECE0, 0x605C54, 0x181818, 85, 85, 14, 0, 100, 0, HC_TILES, 2, 0.02f, HB_TILES, 30, 2, 0.02f, 0, 0, 0},
    {"Terracotta Tiles", 0xB8603C, 0x8C8478, 0xA85434, 30, 30, 2, 0, 100, 0, HC_TILES, 2, 0.07f, HB_TILES, 50, 2, 0.07f, 0, 0, 0},
    {"Hexagon Tiles", 0xE8E4D8, 0x706C64, 0xB0A890, 80, 80, 10, 0, 100, 0, HC_HEX, 3.5f, 0.08f, HB_HEX, 50, 3.5f, 0.08f, 0, 0, 0},
    {"Roman Mosaic", 0xD8C098, 0x7C4430, 0x585048, 50, 40, 3, 0, 100, 0, HC_MOSAIC, 8, 0.08f, HB_PATTERN, 50, 1, 0.5f, 0, 0, 0},
    {"Roof Tiles", 0xB85838, 0x6C2C1C, 0x8C4028, 15, 18, 0, 0, 100, 0, HC_SCALES, 2.5f, 0.6f, HB_SCALES, 80, 2.5f, 0.5f, 0, 0, 0},
    {"Roof Slates", 0x586470, 0x2C343C, 0x707C88, 35, 35, 3, 0, 100, 0, HC_SCALES, 2.5f, 0.6f, HB_SCALES, 70, 2.5f, 0.5f, 0, 0, 0},
};
static const struct Lib woods[] = {
    {"Oak", 0xC09458, 0x8C6030, 0, 35, 25, 0, 0, 100, 0, HC_WOOD, 5, 0.5f, NO_B, 0, 0, 0},
    {"Pine", 0xE8C890, 0xC08848, 0, 30, 25, 0, 0, 100, 0, HC_WOOD, 3.5f, 0.35f, NO_B, 0, 0, 0},
    {"Mahogany", 0x8C3C20, 0x501C0C, 0, 70, 60, 7, 0, 100, 0, HC_WOOD, 7, 0.6f, NO_B, 0, 0, 0},
    {"Walnut", 0x6C4428, 0x38200F, 0, 55, 45, 4, 0, 100, 0, HC_WOOD, 6, 0.9f, NO_B, 0, 0, 0},
    {"Cherry", 0xB86038, 0x8C3C20, 0, 60, 55, 5, 0, 100, 0, HC_WOOD, 6, 0.5f, NO_B, 0, 0, 0},
    {"Ebony", 0x241C1A, 0x0C0808, 0, 75, 65, 8, 0, 100, 0, HC_WOOD, 9, 0.4f, NO_B, 0, 0, 0},
    {"Birch", 0xF0DCB8, 0xD8B888, 0, 40, 30, 1, 0, 100, 0, HC_GRAIN, 1.5f, 0.6f, NO_B, 0, 0, 0},
    {"Teak", 0xA87038, 0x70441C, 0, 40, 35, 2, 0, 100, 0, HC_GRAIN, 1.5f, 1, HB_GRAIN, 15, 1.5f, 0.5f, 0, 0, 0},
    {"Maple Burl", 0xD09850, 0x8C5420, 0x603010, 70, 65, 8, 0, 100, 0, HC_LEOPARD, 3, 0.15f, NO_B, 0, 0, 0},
    {"Driftwood", 0xB0A898, 0x78705F, 0, 0, 0, 0, 0, 100, 0, HC_GRAIN, 1.2f, 1.2f, HB_GRAIN, 70, 1.2f, 0.5f, 0, 0, 0},
    {"Bark", 0x6C5038, 0x2C1C10, 0x8C7050, 0, 0, 0, 0, 100, 0, HC_CRACKS, 4, 0.25f, HB_CRACKS, 95, 4, 0.4f, 0, 0, 0},
    {"Oak Boards", 0xC89C60, 0x885C2C, 0x3C2410, 45, 35, 2, 0, 100, 0, HC_PLANKS, 3, 0.5f, HB_PLANKS, 50, 3, 0.5f, 0, 0, 0},
    {"Dark Boards", 0x704828, 0x3C2210, 0x180C04, 60, 55, 6, 0, 100, 0, HC_PLANKS, 3, 0.5f, HB_PLANKS, 50, 3, 0.5f, 0, 0, 0},
    {"Ship's Deck", 0xB08858, 0x84603C, 0x181410, 15, 15, 0, 0, 100, 0, HC_PLANKS, 5, 0.4f, HB_PLANKS, 60, 5, 0.5f, 0, 0, 0},
    {"Weathered Boards", 0xA8A090, 0x706858, 0x2C2820, 0, 0, 0, 0, 100, 0, HC_PLANKS, 2.5f, 0.8f, HB_PLANKS, 90, 2.5f, 0.5f, 0, 0, 0},
    {"Parquet", 0xC8945C, 0x8C5828, 0x3C200C, 70, 65, 8, 0, 100, 0, HC_PARQUET, 1.5f, 0.6f, HB_PARQUET, 20, 1.5f, 0.5f, 0, 0, 0},
    {"Cork", 0xC89860, 0x8C6030, 0x58381C, 0, 0, 0, 0, 100, 0, HC_GRANITE, 2.5f, 0.45f, HB_LUMPS, 30, 10, 0.5f, 0, 0, 0},
    {"Bamboo", 0xD8C070, 0xB09040, 0x80682C, 45, 40, 2, 0, 100, 0, HC_GRAIN, 1, 0.5f, HB_RIBS, 80, 5, 0.5f, 0, 0, 0},
};
static const struct Lib fabrics[] = {
    {"Linen", 0xE0D4B8, 0xB0A484, 0xD0C4A4, 0, 0, 0, 0, 100, 0, HC_WEAVE, 18, 0.9f, HB_WEAVE, 50, 18, 0.5f, 0, 0, 0},
    {"White Cotton", 0xF4F4F2, 0xD0D0D0, 0xF0F0F0, 0, 0, 0, 0, 100, 0, HC_WEAVE, 26, 0.7f, HB_WEAVE, 30, 26, 0.5f, 0, 0, 0},
    {"Denim", 0x3C5484, 0x24345C, 0xA0B0C8, 0, 0, 0, 0, 100, 0, HC_WEAVE, 22, 1, HB_WEAVE, 50, 22, 0.5f, 0, 0, 0},
    {"Canvas", 0xC8B890, 0x988860, 0xB8A880, 0, 0, 0, 0, 100, 0, HC_WEAVE, 12, 1, HB_WEAVE, 70, 12, 0.5f, 0, 0, 0},
    {"Burlap", 0xA88850, 0x503C1C, 0x947440, 0, 0, 0, 0, 100, 0, HC_WEAVE, 8, 1.4f, HB_WEAVE, 90, 8, 0.5f, 0, 0, 0},
    {"Red Velvet", 0x90101C, 0xD04858, 0, 0, 0, 0, 0, 100, 0, HC_CLOUDS, 1.5f, 0.5f, HB_LUMPS, 15, 2, 0.5f, 0, 0, 0},
    {"Blue Velvet", 0x182880, 0x5068C8, 0, 0, 0, 0, 0, 100, 0, HC_CLOUDS, 1.5f, 0.5f, HB_LUMPS, 15, 2, 0.5f, 0, 0, 0},
    {"Silk", 0xE8D0C0, 0xF8ECE4, 0, 35, 75, 6, 0, 100, 0, HC_GRAIN, 2, 0.4f, HB_LUMPS, 20, 1.2f, 0.5f, 0, 0, 0},
    {"Gold Satin", 0xD8A840, 0xF4D890, 0, 30, 85, 8, 0, 100, 0, HC_GRAIN, 2, 0.4f, HB_LUMPS, 25, 1.2f, 0.5f, 0, 0, 0},
    {"Wool", 0xD8D0C4, 0xA89C8C, 0, 0, 0, 0, 0, 100, 0, HC_CELLS, 9, 0, HB_CELLS, 90, 9, 0.5f, 0, 0, 0},
    {"Knitting", 0xB03038, 0x701820, 0x983038, 0, 0, 0, 0, 100, 0, HC_SCALES, 7, 0.5f, HB_SCALES, -90, 7, 0.5f, 0, 0, 0},
    {"Felt", 0x287038, 0x389048, 0x1C5428, 0, 0, 0, 0, 100, 0, HC_SAND, 1.5f, 0.6f, HB_ROUGH, 20, 40, 0.5f, 0, 0, 0},
    {"Red Tartan", 0xB81C20, 0x183828, 0xF0E080, 0, 0, 0, 0, 100, 0, HC_PLAID, 2, 0.9f, HB_WEAVE, 20, 24, 0.5f, 0, 0, 0},
    {"Green Tartan", 0x1C5C38, 0x101C40, 0xE0E0E0, 0, 0, 0, 0, 100, 0, HC_PLAID, 2, 0.7f, HB_WEAVE, 20, 24, 0.5f, 0, 0, 0},
    {"Gingham", 0xF8F8F8, 0xC02030, 0xC02030, 0, 0, 0, 0, 100, 0, HC_PLAID, 4, 0, HB_WEAVE, 20, 24, 0.5f, 0, 0, 0},
    {"Deck Chair", 0xF4F0E4, 0x2858A8, 0, 0, 0, 0, 0, 100, 0, HC_STRIPES, 3, 0.5f, HB_WEAVE, 40, 18, 0.5f, 0, 0, 0},
    {"Polka Dots", 0xE03848, 0xFFFFFF, 0, 0, 0, 0, 0, 100, 0, HC_DOTS, 3.5f, 0.25f, NO_B, 0, 0, 0},
    {"Camouflage", 0x788058, 0x3C4828, 0x5C4028, 0, 0, 0, 0, 100, 0, HC_CAMO, 1.5f, 0.5f, HB_WEAVE, 30, 22, 0.5f, 0, 0, 0},
    {"Carpet", 0x783038, 0x9C4850, 0x582028, 0, 0, 0, 0, 100, 0, HC_SAND, 1.2f, 0.9f, HB_ROUGH, 80, 30, 0.5f, 0, 0, 0},
};
static const struct Lib skins[] = {
    {"Brown Leather", 0x6C4024, 0x40220F, 0, 35, 40, 2, 0, 100, 0, HC_CELLS, 9, 0.1f, HB_CELLS, 50, 9, 0.5f, 0, 0, 0},
    {"Black Leather", 0x1C1A1A, 0x0A0A0A, 0, 45, 55, 4, 0, 100, 0, HC_CELLS, 9, 0.1f, HB_CELLS, 50, 9, 0.5f, 0, 0, 0},
    {"Red Leather", 0xA02020, 0x601010, 0, 45, 55, 4, 0, 100, 0, HC_CELLS, 9, 0.1f, HB_CELLS, 50, 9, 0.5f, 0, 0, 0},
    {"Suede", 0xB08860, 0x987048, 0, 0, 0, 0, 0, 100, 0, HC_CLOUDS, 3, 0.45f, HB_ROUGH, 25, 35, 0.5f, 0, 0, 0},
    {"Crocodile", 0x486038, 0x1C2C14, 0x6C8048, 50, 55, 4, 0, 100, 0, HC_CRACKS, 4, 0.15f, HB_CRACKS, 80, 4, 0.5f, 0, 0, 0},
    {"Snake", 0x98884C, 0x2C2810, 0x5C6830, 55, 60, 5, 0, 100, 0, HC_SCALES, 6, 0.9f, HB_SCALES, 60, 6, 0.5f, 0, 0, 0},
    {"Dragon", 0xA02818, 0x300804, 0xD07020, 65, 75, 8, 0, 100, 0, HC_SCALES, 3, 0.7f, HB_SCALES, 90, 3, 0.5f, 0, 0, 0},
    {"Fish", 0xA8B8C0, 0x506878, 0xD8E4E8, 75, 90, 18, 0, 100, 0, HC_SCALES, 5, 0.8f, HB_SCALES, 45, 5, 0.5f, 0, 0, 0},
    {"Goldfish", 0xF08820, 0xB84408, 0xFFC860, 75, 85, 12, 0, 100, 0, HC_SCALES, 5, 0.8f, HB_SCALES, 45, 5, 0.5f, 0, 0, 0},
    {"Elephant", 0x807870, 0x504840, 0, 5, 8, 0, 0, 100, 0, HC_CRACKS, 7, 0.3f, HB_CRACKS, 60, 7, 0.5f, 0, 0, 0},
    {"Zebra", 0xF4F0E8, 0x141414, 0, 5, 8, 0, 0, 100, 0, HC_ZEBRA, 1.3f, 0.5f, NO_B, 0, 0, 0},
    {"Tiger", 0xE08828, 0x181008, 0, 5, 8, 0, 0, 100, 0, HC_ZEBRA, 1.4f, 0, NO_B, 0, 0, 0},
    {"Leopard", 0xE0B060, 0x281808, 0xA86828, 5, 8, 0, 0, 100, 0, HC_LEOPARD, 3.5f, 0.28f, NO_B, 0, 0, 0},
    {"Giraffe", 0x984C1C, 0xF0D8A0, 0, 5, 8, 0, 0, 100, 0, HC_CRACKS, 2.5f, 0.16f, NO_B, 0, 0, 0},
    {"Cow", 0xF8F4EC, 0x1C1410, 0xF8F4EC, 5, 8, 0, 0, 100, 0, HC_CAMO, 0.9f, 0.5f, NO_B, 0, 0, 0},
    {"Ladybird", 0xD01810, 0x101010, 0, 85, 90, 10, 0, 100, 0, HC_SPOTS, 2.5f, 0, NO_B, 0, 0, 0},
    {"Ivory", 0xF4ECD4, 0xE0D0A8, 0, 60, 55, 4, 0, 100, 0, HC_GRAIN, 0.8f, 0.5f, NO_B, 0, 0, 0},
    {"Bone", 0xE8DCC0, 0xC0AC84, 0, 15, 15, 0, 0, 100, 0, HC_CLOUDS, 2, 0.48f, HB_LUMPS, 20, 5, 0.5f, 0, 0, 0},
    {"Tortoiseshell", 0xC87820, 0x38180C, 0x783410, 85, 85, 10, 15, 150, 40, HC_CAMO, 1.6f, 0.5f, NO_B, 0, 0, 0},
};
static const struct Lib liquids[] = {
    {"Still Water", 0xE0F4F8, 0, 0, 95, 100, 22, 88, 133, 2, NO_C, NO_B, 0, 0, 0},
    {"Rippled Water", 0xC8E8F0, 0, 0, 92, 95, 25, 80, 133, 5, NO_C, HB_RIPPLES, 45, 2, 0.5f, 0, 0, 0},
    {"Sea", 0x1C5C78, 0x48A0A8, 0, 90, 95, 35, 25, 133, 30, HC_CLOUDS, 0.6f, 0.5f, HB_WAVES, 30, 1.5f, 0.5f, 0, 0, 0},
    {"Deep Ocean", 0x08243C, 0, 0, 90, 95, 40, 0, 133, 0, NO_C, HB_WAVES, 30, 1, 0.5f, 0, 0, 0},
    {"Foaming Sea", 0x206880, 0xF0F8F8, 0xFFFFFF, 80, 80, 25, 0, 133, 0, HC_VEINS, 1.5f, 0.2f, HB_WAVES, 35, 1.5f, 0.5f, 0, 0, 0},
    {"Swamp", 0x485020, 0x283010, 0x687830, 75, 75, 18, 0, 133, 0, HC_CAMO, 1, 0.5f, HB_RIPPLES, 15, 1, 0.5f, 0, 0, 0},
    {"Oil", 0x0C0A08, 0x402858, 0x185050, 92, 100, 35, 0, 147, 0, HC_CAMO, 0.7f, 0.5f, NO_B, 0, 0, 0},
    {"Petrol Film", 0x282838, 0xC040A0, 0x30C0A0, 92, 100, 35, 0, 140, 0, HC_STRATA, 1.5f, 1.8f, NO_B, 0, 0, 0},
    {"Mercury", 0xD0D4DC, 0, 0, 96, 100, 80, 0, 100, 0, NO_C, HB_LUMPS, 12, 1, 0.5f, 0, 0, 0},
    {"Red Wine", 0x780818, 0, 0, 92, 100, 15, 60, 134, 35, NO_C, NO_B, 0, 0, 0},
    {"Beer", 0xE8A020, 0, 0, 90, 95, 12, 75, 133, 15, NO_C, NO_B, 0, 0, 0},
    {"Milk", 0xFCFAF4, 0, 0, 75, 65, 6, 0, 135, 0, NO_C, NO_B, 0, 0, 0},
    {"Honey", 0xE89010, 0, 0, 88, 95, 12, 60, 150, 35, NO_C, NO_B, 0, 0, 0},
    {"Blood", 0x880808, 0, 0, 88, 95, 12, 5, 135, 0, NO_C, NO_B, 0, 0, 0},
    {"Slime", 0x58C818, 0x308808, 0xA0F060, 85, 95, 12, 35, 140, 40, HC_CAMO, 1.2f, 0.5f, HB_LUMPS, 35, 2, 0.5f, 0, 0, 0},
    {"Wet Paint", 0, 0, 0, 90, 100, 14, 0, 100, 0, NO_C, HB_LUMPS, 12, 2, 0.5f, 0, 0, OWN},
};
static const struct Lib nature[] = {
    {"Grass", 0x488828, 0x2C6018, 0x80B048, 0, 0, 0, 0, 100, 0, HC_SAND, 2, 1, HB_ROUGH, 90, 35, 0.5f, 0, 0, 0},
    {"Meadow", 0x5C9838, 0x386C20, 0xF0E060, 0, 0, 0, 0, 100, 0, HC_GRANITE, 1.6f, 0.5f, HB_LUMPS, 70, 8, 0.5f, 0, 0, 0},
    {"Dry Grass", 0xC0A858, 0x907830, 0xE0CC88, 0, 0, 0, 0, 100, 0, HC_SAND, 2, 1, HB_ROUGH, 90, 35, 0.5f, 0, 0, 0},
    {"Moss", 0x507828, 0x2C4C14, 0x80A040, 0, 0, 0, 0, 100, 0, HC_CELLS, 9, 0.6f, HB_CELLS, 90, 9, 0.5f, 0, 0, 0},
    {"Leaf", 0x388C2C, 0x90C860, 0x286818, 40, 40, 2, 0, 100, 0, HC_CRACKS, 4, 0.08f, HB_CRACKS, 30, 4, 0.15f, 0, 0, 0},
    {"Autumn Leaves", 0xC86020, 0xE8B030, 0x8C2414, 5, 8, 0, 0, 100, 0, HC_MOSAIC, 5, 0.05f, HB_CRACKS, 50, 5, 0.3f, 0, 0, 0},
    {"Soil", 0x5C4028, 0x38240F, 0x806040, 0, 0, 0, 0, 100, 0, HC_GRANITE, 2, 0.5f, HB_LUMPS, 90, 7, 0.5f, 0, 0, 0},
    {"Mud", 0x5C4830, 0x443420, 0, 55, 55, 8, 0, 100, 0, HC_CLOUDS, 1.5f, 0.45f, HB_LUMPS, 60, 2.5f, 0.5f, 0, 0, 0},
    {"Dry Lake", 0xC8A878, 0x583C20, 0, 0, 0, 0, 0, 100, 0, HC_CRACKS, 2.5f, 0.1f, HB_CRACKS, 80, 2.5f, 0.15f, 0, 0, 0},
    {"Beach Sand", 0xE8D4A4, 0xC8AC74, 0x8C7040, 0, 0, 0, 0, 100, 0, HC_SAND, 2, 0.9f, HB_ROUGH, 30, 50, 0.5f, 0, 0, 0},
    {"Dunes", 0xE0B878, 0xC89858, 0xB08048, 0, 0, 0, 0, 100, 0, HC_SAND, 2, 0.8f, HB_RIPPLES, 70, 3, 0.6f, 0, 0, 0},
    {"Gravel", 0xA09890, 0x403C38, 0xC8C4BC, 0, 0, 0, 0, 100, 0, HC_CELLS, 9, 0.9f, HB_CELLS, 95, 9, 0.5f, 0, 0, 0},
    {"Snow", 0xF8FAFF, 0xE0E8F8, 0, 40, 20, 0, 0, 100, 0, HC_CLOUDS, 1, 0.5f, HB_LUMPS, 35, 3, 0.5f, 0, 0, 0},
    {"Ice", 0xD0ECF8, 0xF8FCFF, 0xA0D0E8, 92, 100, 15, 65, 131, 15, HC_VEINS, 1.5f, 0.1f, HB_LUMPS, 15, 2, 0.5f, 0, 0, 0},
    {"Glacier", 0xA8D8F0, 0xF4FAFF, 0x60A8D0, 75, 80, 10, 20, 131, 40, HC_STRATA, 1.5f, 1, HB_LUMPS, 40, 2, 0.5f, 0, 0, 0},
    {"Blue Sky", 0x4888D8, 0xFFFFFF, 0, 0, 0, 0, 0, 100, 0, HC_CLOUDS, 1.3f, 0.5f, NO_B, 0, 0, MF_FLAT},
    {"Storm Sky", 0x384450, 0x98A4B0, 0, 0, 0, 0, 0, 100, 0, HC_CLOUDS, 1.3f, 0.42f, NO_B, 0, 0, MF_FLAT},
    {"Sunset Sky", 0xF07838, 0x783868, 0xFFD070, 0, 0, 0, 0, 100, 0, HC_STRATA, 1, 0.6f, NO_B, 0, 0, MF_FLAT},
};
static const struct Lib foods[] = {
    {"Chocolate", 0x502814, 0, 0, 50, 50, 4, 0, 100, 0, NO_C, NO_B, 0, 0, 0},
    {"White Chocolate", 0xF4E4BC, 0, 0, 50, 45, 3, 0, 100, 0, NO_C, NO_B, 0, 0, 0},
    {"Cheese", 0xF4C040, 0xC88C18, 0, 35, 30, 1, 0, 100, 0, HC_SPOTS, 2, 0, HB_DENTS, 60, 2, 0.5f, 0, 0, 0},
    {"Blue Cheese", 0xF4ECD4, 0x486878, 0x80988C, 20, 20, 0, 0, 100, 0, HC_VEINS, 2, 0.15f, HB_LUMPS, 25, 5, 0.5f, 0, 0, 0},
    {"Bread Crust", 0xC07C30, 0x7C4010, 0xE8B870, 5, 8, 0, 0, 100, 0, HC_RUST, 1.5f, 0.5f, HB_LUMPS, 50, 4, 0.5f, 0, 0, 0},
    {"Sponge Cake", 0xF0CC70, 0xC89838, 0, 0, 0, 0, 0, 100, 0, HC_CELLS, 11, 0, HB_CELLS, -80, 11, 0.5f, 0, 0, 0},
    {"Biscuit", 0xD8A058, 0x503018, 0xA87030, 0, 0, 0, 0, 100, 0, HC_GRANITE, 1, 0.28f, HB_LUMPS, 40, 9, 0.5f, 0, 0, 0},
    {"Orange Peel", 0xF08810, 0, 0, 55, 55, 3, 0, 100, 0, NO_C, HB_CELLS, -35, 12, 0.5f, 0, 0, 0},
    {"Lemon Peel", 0xF4DC30, 0, 0, 55, 55, 3, 0, 100, 0, NO_C, HB_CELLS, -30, 12, 0.5f, 0, 0, 0},
    {"Apple", 0xC02018, 0xE8C040, 0x98280C, 80, 80, 8, 0, 100, 0, HC_CLOUDS, 1.2f, 0.52f, NO_B, 0, 0, 0},
    {"Water Melon", 0x58A038, 0x184C18, 0, 65, 60, 5, 0, 100, 0, HC_ZEBRA, 1, 0.35f, NO_B, 0, 0, 0},
    {"Strawberry", 0xD81C20, 0xF4D868, 0, 65, 65, 5, 0, 100, 0, HC_DOTS, 6, 0.14f, HB_CELLS, -40, 7, 0.5f, 0, 0, 0},
    {"Jelly", 0xE02848, 0, 0, 88, 95, 10, 65, 134, 20, NO_C, NO_B, 0, 0, 0},
    {"Ice Cream", 0xF8DCE0, 0xE890A4, 0, 10, 15, 0, 0, 100, 0, HC_STRATA, 1, 1.2f, HB_LUMPS, 45, 4, 0.5f, 0, 0, 0},
    {"Candy Cane", 0xFFFFFF, 0xD81828, 0, 80, 85, 8, 0, 100, 0, HC_STRIPES, 3, 0.5f, NO_B, 0, 0, 0},
    {"Sugar", 0xFCFCFC, 0xD8DCE0, 0xFFFFFF, 60, 40, 0, 0, 100, 0, HC_SAND, 2, 0.6f, HB_ROUGH, 90, 45, 0.5f, 0, 0, 0},
};
static const struct Lib paints[] = {
    {"White Plastic", 0xF0F0F0, 0, 0, 55, 70, 2, 0, 100, 0, NO_C, NO_B, 0, 0, 0},
    {"Black Plastic", 0x181818, 0, 0, 55, 70, 3, 0, 100, 0, NO_C, NO_B, 0, 0, 0},
    {"Beige Computer", 0xD8CCB0, 0xC8BCA0, 0xC8BCA0, 20, 25, 0, 0, 100, 0, HC_SAND, 2, 0.5f, HB_ROUGH, 15, 45, 0.5f, 0, 0, 0},
    {"Rubber", 0x242426, 0, 0, 10, 15, 0, 0, 100, 0, NO_C, HB_ROUGH, 8, 30, 0.5f, 0, 0, 0},
    {"Tyre", 0x1E1E20, 0, 0, 12, 18, 0, 0, 100, 0, NO_C, HB_RIBS, 90, 6, 0.5f, 0, 0, 0},
    {"Racing Red", 0xC80C10, 0, 0, 93, 100, 20, 0, 100, 0, NO_C, NO_B, 0, 0, 0},
    {"Metallic Blue", 0x1C48A0, 0x3C78D8, 0x0C2C70, 90, 100, 24, 0, 100, 0, HC_MOSAIC, 30, 0, NO_B, 0, 0, 0},
    {"Metallic Green", 0x106848, 0x30A078, 0x084830, 90, 100, 24, 0, 100, 0, HC_MOSAIC, 30, 0, NO_B, 0, 0, 0},
    {"Metallic Silver", 0xA8ACB4, 0xD0D4DC, 0x80848C, 90, 100, 26, 0, 100, 0, HC_MOSAIC, 30, 0, NO_B, 0, 0, 0},
    {"Glitter", 0xC02080, 0xFFC0F0, 0x600840, 90, 100, 20, 0, 100, 0, HC_MOSAIC, 22, 0, HB_CELLS, 70, 22, 0.5f, 0, 0, 0},
    {"Flaking Paint", 0x4888A0, 0xB0A898, 0x8C4C20, 30, 30, 1, 0, 100, 0, HC_RUST, 1.3f, 0.47f, HB_PATTERN, 40, 1, 0.5f, 0, 0, 0},
    {"Porcelain", 0xF8F8F4, 0, 0, 90, 95, 12, 0, 100, 0, NO_C, NO_B, 0, 0, 0},
    {"Crackle Glaze", 0x80A8A0, 0x384840, 0, 88, 90, 12, 0, 100, 0, HC_CRACKS, 4, 0.04f, NO_B, 0, 0, 0},
    {"Willow Pattern", 0xF4F6FA, 0x2848A0, 0x90A8D8, 90, 95, 12, 0, 100, 0, HC_LEOPARD, 2.5f, 0.12f, NO_B, 0, 0, 0},
    {"Carbon Fibre", 0x282A2C, 0x0C0C0E, 0x484C50, 85, 95, 15, 0, 100, 0, HC_WEAVE, 10, 0.9f, NO_B, 0, 0, 0},
    {"Paper", 0xF8F4E8, 0xE8E0CC, 0, 0, 0, 0, 0, 100, 0, HC_CLOUDS, 3, 0.5f, HB_LUMPS, 8, 8, 0.5f, 0, 0, 0},
    {"Cardboard", 0xC09C68, 0xA88450, 0x8C6C3C, 0, 0, 0, 0, 100, 0, HC_GRAIN, 1.5f, 0.7f, NO_B, 0, 0, 0},
    {"Parchment", 0xE8D4A0, 0xB89458, 0x8C6830, 5, 8, 0, 0, 100, 0, HC_RUST, 1, 0.46f, HB_LUMPS, 15, 4, 0.5f, 0, 0, 0},
    {"Wax", 0xF0E4C0, 0, 0, 40, 45, 2, 15, 140, 80, NO_C, NO_B, 0, 0, 0},
};
static const struct Lib patterns[] = {
    {"Boing Ball", 0xFFFFFF, 0xE01818, 0, 75, 75, 5, 0, 100, 0, HC_CHECK, 2, 0, NO_B, 0, 0, 0},
    {"Chess Board", 0xF0E8D8, 0x181818, 0, 75, 75, 10, 0, 100, 0, HC_CHECK, 2, 0, NO_B, 0, 0, 0},
    {"Racing Flag", 0xFFFFFF, 0x000000, 0, 20, 20, 0, 0, 100, 0, HC_CHECK, 5, 0, NO_B, 0, 0, 0},
    {"Warning Stripes", 0xF0C818, 0x181818, 0, 45, 50, 2, 0, 100, 0, HC_STRIPES, 2.5f, 0.5f, NO_B, 0, 0, 0},
    {"Barber Stripes", 0xFFFFFF, 0xC82028, 0, 60, 60, 4, 0, 100, 0, HC_STRIPES, 4, 0.5f, NO_B, 0, 0, 0},
    {"Target", 0xFFFFFF, 0xD02020, 0, 20, 20, 0, 0, 100, 0, HC_RINGS, 3, 0, NO_B, 0, 0, 0},
    {"White Dots", 0x2858B0, 0xFFFFFF, 0, 50, 50, 2, 0, 100, 0, HC_DOTS, 4, 0.28f, NO_B, 0, 0, 0},
    {"Blueprint", 0x1C4890, 0xB0D0F0, 0x1C4890, 0, 0, 0, 0, 100, 0, HC_TILES, 4, 0.07f, NO_B, 0, 0, 0},
    {"Honeycomb", 0xF0B030, 0x805010, 0xE89820, 60, 65, 5, 0, 100, 0, HC_HEX, 4, 0.2f, HB_HEX, -80, 4, 0.2f, 0, 0, 0},
    {"Football", 0xF8F8F8, 0x181818, 0x181818, 60, 60, 3, 0, 100, 0, HC_HEX, 2.5f, 0.05f, HB_HEX, 50, 2.5f, 0.1f, 0, 0, 0},
    {"Retro Squares", 0xE88030, 0xF8E8C0, 0x804020, 20, 20, 0, 0, 100, 0, HC_TILES, 2, 0.35f, NO_B, 0, 0, 0},
    {"Jigsaw", 0xD8D8D8, 0x303030, 0xA8C0D8, 45, 50, 2, 0, 100, 0, HC_CRACKS, 2.5f, 0.03f, HB_CRACKS, 40, 2.5f, 0.06f, 0, 0, 0},
    {"Marbled Paper", 0xE8D8C0, 0x983040, 0x284878, 10, 12, 0, 0, 100, 0, HC_STRATA, 2.5f, 2.2f, NO_B, 0, 0, 0},
    {"Rainbow Layers", 0xE83040, 0x3060E0, 0xF0E040, 40, 45, 2, 0, 100, 0, HC_STRATA, 2, 0, NO_B, 0, 0, 0},
    {"Golf Ball Dents", 0xF8F8F8, 0, 0, 60, 65, 2, 0, 100, 0, NO_C, HB_DENTS, 60, 8, 0.5f, 0, 0, 0},
    {"Cells", 0x60B0A0, 0x184840, 0xA0E0D0, 65, 65, 5, 0, 100, 0, HC_CELLS, 3, 0.5f, HB_CELLS, 70, 3, 0.5f, 0, 0, 0},
};
static const struct Lib lights[] = {
    {"Light Bulb", 0xFFF8E0, 0, 0, 0, 0, 0, 0, 100, 0, NO_C, NO_B, 50, 50, MF_FLAT},
    {"Red Neon", 0xE81010, 0, 0, 0, 0, 0, 0, 100, 0, NO_C, NO_B, 40, 30, MF_FLAT},
    {"Blue Neon", 0x1850F0, 0, 0, 0, 0, 0, 0, 100, 0, NO_C, NO_B, 40, 30, MF_FLAT},
    {"Green Neon", 0x10D830, 0, 0, 0, 0, 0, 0, 100, 0, NO_C, NO_B, 40, 30, MF_FLAT},
    {"Pink Neon", 0xE820A0, 0, 0, 0, 0, 0, 0, 100, 0, NO_C, NO_B, 40, 30, MF_FLAT},
    {"Laser", 0xFF1818, 0, 0, 0, 0, 0, 0, 100, 0, NO_C, NO_B, 25, 30, MF_FLAT},
    {"Fire", 0xE03808, 0xFF9818, 0xFFF0A0, 0, 0, 0, 30, 100, 0, HC_FLAMES, 1, 0.7f, NO_B, 30, 15, MF_FLAT},
    {"Blue Flame", 0x1838C0, 0x4898FF, 0xE0F4FF, 0, 0, 0, 40, 100, 0, HC_FLAMES, 1, 0.7f, NO_B, 30, 15, MF_FLAT},
    {"Glowing Lava", 0x281410, 0xFF7010, 0xFFC840, 0, 0, 0, 0, 100, 0, HC_VEINS, 1.3f, 0.3f, HB_LUMPS, 60, 2.5f, 0.5f, 10, 15, 0},
    {"Embers", 0x301008, 0xFF5008, 0xFFD060, 0, 0, 0, 0, 100, 0, HC_RUST, 2, 0.52f, HB_LUMPS, 60, 5, 0.5f, 12, 20, 0},
    {"Plasma", 0x401080, 0xE060FF, 0xFFFFFF, 0, 0, 0, 20, 100, 0, HC_VEINS, 1.5f, 0.35f, NO_B, 30, 20, MF_FLAT},
    {"Force Field", 0x40C0FF, 0xC0F0FF, 0, 60, 60, 0, 80, 100, 0, HC_HEX, 4, 0.12f, NO_B, 15, 15, MF_FLAT},
    {"Green Screen", 0x0C2C10, 0x50FF70, 0, 80, 80, 8, 0, 100, 0, HC_STRIPES, 14, 0.35f, NO_B, 8, 15, MF_FLAT},
    {"Radioactive", 0x60FF20, 0x208800, 0xE0FFA0, 50, 50, 0, 20, 130, 20, HC_CAMO, 2, 0.5f, NO_B, 30, 12, MF_FLAT},
};
static const struct Lib planets[] = {
    {"Starry Night", 0x04040C, 0xFFFFFF, 0x281848, 0, 0, 0, 0, 100, 0, HC_STARS, 8, 0.16f, NO_B, 0, 0, MF_FLAT},
    {"Nebula", 0x080418, 0x8C3090, 0x3060C8, 0, 0, 0, 0, 100, 0, HC_CAMO, 0.6f, 0.5f, NO_B, 0, 0, MF_FLAT},
    {"Blue Planet", 0x1848A0, 0x488838, 0xC8A868, 50, 40, 3, 0, 100, 0, HC_CAMO, 1.3f, 0.5f, HB_LUMPS, 15, 3, 0.5f, 0, 0, 0},
    {"Red Planet", 0xC06030, 0x8C3C1C, 0xE0A070, 0, 0, 0, 0, 100, 0, HC_RUST, 1, 0.52f, HB_LUMPS, 45, 3, 0.5f, 0, 0, 0},
    {"Moon", 0xB0B0AC, 0x80807C, 0x686864, 0, 0, 0, 0, 100, 0, HC_CLOUDS, 1.2f, 0.45f, HB_CELLS, -60, 3, 0.5f, 0, 0, 0},
    {"Gas Giant", 0xE0C8A0, 0xB07040, 0xF8F0E0, 0, 0, 0, 0, 100, 0, HC_STRATA, 1.8f, 0.25f, NO_B, 0, 0, 0},
    {"Ice Giant", 0x60B0D8, 0x88D0F0, 0x4888C0, 10, 10, 0, 0, 100, 0, HC_STRATA, 1.5f, 0.2f, NO_B, 0, 0, 0},
    {"Sun", 0xFFC020, 0xFF7008, 0xFFF8C0, 0, 0, 0, 0, 100, 0, HC_RUST, 3, 0.5f, NO_B, 60, 20, MF_FLAT},
    {"Asteroid", 0x6C6058, 0x443C34, 0x8C8074, 0, 0, 0, 0, 100, 0, HC_GRANITE, 1, 0.5f, HB_CELLS, -90, 2, 0.5f, 0, 0, 0},
    {"Space Ship", 0xB0B4B8, 0x686C70, 0xC4C8CC, 45, 55, 8, 0, 100, 0, HC_TILES, 3, 0.03f, HB_TILES, 50, 3, 0.04f, 0, 0, 0},
    {"Heat Shield", 0x202224, 0x080808, 0x2C2E30, 25, 25, 0, 0, 100, 0, HC_HEX, 7, 0.07f, HB_HEX, 60, 7, 0.07f, 0, 0, 0},
    {"Gold Foil", 0xF0B838, 0xD89820, 0xFFDC78, 80, 100, 50, 0, 100, 0, HC_MOSAIC, 3, 0, HB_CRACKS, 60, 3, 0.9f, 0, 0, 0},
};

static const struct { const char *name; const struct Lib *l; int n; } groups[] = {
#define G(name, l) {name, l, COUNT(l)}
    G("Basic", basics), G("Metal", metals), G("Glass", glasses), G("Gems", gems), G("Stone", stones), G("Walls and tiles", masonry), G("Wood", woods), G("Cloth", fabrics),
    G("Leather and skin", skins), G("Liquids", liquids), G("Earth and plants", nature), G("Food", foods), G("Paint and plastic", paints), G("Patterns", patterns), G("Light and fire", lights), G("Space", planets)};

int lib_groups(void) { return COUNT(groups); }
int lib_count(int g) { return groups[g].n; }
const char *lib_group(int g) { return groups[g].name; }
const char *lib_name(int g, int i) { return groups[g].l[i].name; }
void lib_get(int g, int i, struct Mat *m) {
  static const struct Mat none;
  const struct Lib *l = &groups[g].l[i];
  *m = none;
  str_add(m->name, l->name);
  m->flags = MF_TILE | (l->flags & OWN ? 0 : MF_BASE) | (l->flags & ~(u32)OWN);
  m->base = l->base, m->rgb = l->rgb, m->rgb3 = l->rgb3;
  m->spec = l->spec, m->shine = l->shine, m->mirror = l->mirror, m->clear = l->clear, m->bend = l->bend, m->fog = l->fog;
  m->bump = l->bump, m->glow = l->glow, m->glow_b = l->glow_b;
  m->freq_x = m->freq_y = 1;
  m->col = l->col, m->ca = l->ca, m->cb = l->cb, m->bum = l->bum, m->ba = l->ba, m->bb = l->bb, m->sb = 1;
  m->tex = -1;
}
int lib_find(const char *name, struct Mat *m) {
  int g, i;
  for (g = 0; g < COUNT(groups); ++g)
    for (i = 0; i < groups[g].n; ++i)
      if (str_same(groups[g].l[i].name, name)) return lib_get(g, i, m), 1;
  return 0;
}
void mat_texture(struct Mat *m, const struct Mat *from) {
  const u32 bits = MF_COLOUR | MF_BUMP | MF_CLIP | MF_ENV | MF_BASE | MF_BOX | MF_MIRROR;
  m->flags = (m->flags & ~bits) | (from->flags & bits);
  m->base = from->base, m->rgb = from->rgb, m->rgb3 = from->rgb3, m->cut = from->cut;
  m->col = from->col, m->ca = from->ca, m->cb = from->cb, m->bum = from->bum, m->bump = from->bump, m->ba = from->ba, m->bb = from->bb;
  m->freq_x = from->freq_x, m->freq_y = from->freq_y, m->tex = from->tex;
  copy_mem(m->file, from->file, PATH);
}
static int alike(const struct Mat *a, const struct Mat *b) { /* but for the name */
  return a->flags == b->flags && a->base == b->base && a->rgb == b->rgb && a->rgb3 == b->rgb3 && a->cut == b->cut && a->spec == b->spec && a->shine == b->shine && a->mirror == b->mirror && a->clear == b->clear &&
         a->bend == b->bend && a->fog == b->fog && a->bump == b->bump && a->glow == b->glow && a->glow_b == b->glow_b && a->edge == b->edge && a->freq_x == b->freq_x && a->freq_y == b->freq_y && a->col == b->col &&
         a->bum == b->bum && a->sco == b->sco && a->ca == b->ca && a->cb == b->cb && a->ba == b->ba && a->bb == b->bb && a->sa == b->sa && a->sb == b->sb && str_same(a->file, b->file);
}
int mat_use(const struct Mat *m) {
  struct Mat a = *m;
  const int n = MIN(str_len(m->name), 20);
  int i = 2, k;
  while ((k = mat_find(a.name)) >= 0) { /* one of this name that has been changed: both stay */
    if (alike(&mats[k], m)) return k;
    a.name[n] = ' ', str_num(a.name + n + 1, i);
    if (i++ > 99) break;
  }
  return mat_add(&a);
}

/* ---- a texture as a picture ---- */

static u32 dot_of(const struct Mat *m, const struct Obj *map, u32 rgb, float x, float y, float size) {
  static const struct Surf none;
  struct Surf s = none;
  float lit;
  s.p = v3(x, y, m->col == HC_SPOTS ? 0.5f / m->ca : m->bum == HB_DENTS ? 0.5f / m->ba : 0), s.n = v3(0, 0, 1), s.d = v3(0, 0, -1), s.size = size;
  s.r = (float)(rgb >> 16 & 255) * (1.0f / 255), s.g = (float)(rgb >> 8 & 255) * (1.0f / 255), s.b = (float)(rgb & 255) * (1.0f / 255);
  s.u = x * 0.5f, s.v = y * 0.5f;
  surf_map(&s, map, &same, m);
  lit = clampf(1 + (s.n.y - s.n.x) * 0.5f, 0.2f, 1.6f); /* from above on the left */
  return (u32)(clampf(s.r * lit, 0, 1) * 255 + 0.5f) << 16 | (u32)(clampf(s.g * lit, 0, 1) * 255 + 0.5f) << 8 | (u32)(clampf(s.b * lit, 0, 1) * 255 + 0.5f);
}
static u32 mixed(u32 a, u32 b, float t) {
  const int k = (int)(t * 256);
  return (((a & 0xFF00FF) * (u32)(256 - k) + (b & 0xFF00FF) * (u32)k) >> 8 & 0xFF00FF) | (((a & 0xFF00) * (u32)(256 - k) + (b & 0xFF00) * (u32)k) >> 8 & 0xFF00);
}
static float turns(float a) { /* the nearest size with which the pattern fits into the picture */
  const int k = whole(a * 2 + 0.5f);
  return (float)MAX(k - (k & 1), 2) * 0.5f;
}
const char *mat_picture(const struct Mat *from, u32 rgb, px *to, int w, int h) { /* a square of two units */
  struct Mat m = *from;
  struct Obj *map = obj_new(T_MAP, 0);
  const int flat2 = patt_flat(m.col, 0) || m.col == HC_CHECK || m.col == HC_STRIPES || m.col == HC_NONE;
  const int boards = m.col == HC_PLANKS || m.bum == HB_PLANKS; /* they end at their edges, but not at their ends */
  int x, y;
  const float e = 0.25f; /* so much of it goes over into the other side */
  if (!map) return no_memory;
  if (m.col) m.ca = turns(m.ca > 0 ? m.ca : 1);
  if (m.col == HC_HEX || m.bum == HB_HEX) m.freq_y = m.freq_x * 1.7320508f * (float)MAX(whole(m.ca * 2 / 3.4641016f + 0.5f), 1) / m.ca; /* their rows are not as far apart as their columns */
  if (m.bum) m.ba = turns(m.ba > 0 ? m.ba : 1);
  map->kind = MAP_ALL;
  for (y = 0; y < h; ++y) {
    for (x = 0; x < w; ++x) {
      const float u = ((float)x + 0.5f) * 2 / (float)w, v = 2 - ((float)y + 0.5f) * 2 / (float)h, size = 2.0f / (float)w;
      u32 c = dot_of(&m, map, rgb, u, v, size);
      if (!flat2 || boards || (m.bum && !patt_flat(m.bum, 1) && m.bum != HB_BRICK && !(m.bum == HB_PATTERN && flat2))) { /* chance does not repeat: towards the end it turns into what was before the beginning */
        const float a = clampf((u - 2 * (1 - e)) / (2 * e), 0, 1), b = boards ? 0 : clampf((v - 2 * (1 - e)) / (2 * e), 0, 1);
        if (a > 0) c = mixed(c, dot_of(&m, map, rgb, u - 2, v, size), a);
        if (b > 0) {
          u32 d = dot_of(&m, map, rgb, u, v - 2, size);
          if (a > 0) d = mixed(d, dot_of(&m, map, rgb, u - 2, v - 2, size), a);
          c = mixed(c, d, b);
        }
      }
      to[y * w + x] = c;
    }
    if ((y & 7) == 7 && progress && !progress("Drawing the texture", y, h)) break;
  }
  obj_free(map);
  return y < h ? "Stopped." : 0;
}

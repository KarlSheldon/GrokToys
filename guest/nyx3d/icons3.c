/* The pictures on the tool buttons of Nyx3D; the letters are colours, see paint/ui.c. */
#include "view.h"

static const char *const ic_select[] = {"#..........", "##.........", "#w#........", "#ww#.......", "#www#......", "#wwww#.....", "#ww###.....", "##.#w#.....", "....##.....", 0};
static const char *const ic_move[] = {".....#.....", "....###....", ".....#.....", "..#.bbb.#..", ".###bbb###.", "..#.bbb.#..", ".....#.....", "....###....", ".....#.....", 0};
static const char *const ic_turn[] = {"...rrrr....", "..r....r...", ".r......r..", ".r..bbb.r.r", ".r..bbb.rrr", "....bbb..r.", ".r.........", "..r....r...", "...rrrr....", 0};
static const char *const ic_size[] = {"bbb.......r", "bbb.....rrr", "bbb......rr", "........r.r", ".......r...", "##########.", "#........#.", "#........#.", "##########.", 0};
static const char *const ic_stretch[] = {"...........", "...........", "r..#####..r", ".r.#bbb#.r.", "rrr#bbb#rrr", ".r.#bbb#.r.", "r..#####..r", "...........", "...........", 0};
static const char *const ic_skew[] = {"...........", "...########", "...#bbbbb#.", "..#bbbbb#..", "..#bbbbb#..", ".#bbbbb#...", "#bbbbb#....", "########...", "...........", 0};
static const char *const ic_mirror[] = {".....r.....", "...#.r.#...", "..##.r.##..", ".#b#.r.#w#.", "#bb#.r.#ww#", "#bb#.r.#ww#", "####.r.####", ".....r.....", ".....r.....", 0};
static const char *const ic_bend[] = {"....#####..", "..##ggggg#.", ".#ggg###gg#", ".#gg#...###", "#gg#.......", "#gg#.......", "#gg#.......", "#gg#.......", "####.......", 0};
static const char *const ic_twist[] = {".#######...", ".#ggggg#...", "..#ggg#....", "...#g#.....", "....#......", "...#g#.....", "..#ggg#....", ".#ggggg#...", ".#######...", 0};
static const char *const ic_magnet[] = {".###...###.", ".#w#...#w#.", ".###...###.", ".#r#...#r#.", ".#r#...#r#.", ".#rr###rr#.", "..#rrrrr#..", "...#####...", "...........", 0};
static const char *const ic_reach[] = {".........##", "........#y#", "..##....##.", ".#yy####...", ".#yyyy#....", "..#yy#.....", "..#y#......", ".#yy#......", ".###.......", 0};
static const char *const ic_cursor[] = {".....r.....", ".....r.....", ".....r.....", ".....w.....", "rrrrw.wrrrr", ".....w.....", ".....r.....", ".....r.....", ".....r.....", 0};
static const char *const ic_rect[] = {"...........", ".#########.", ".#bbbbbbb#.", ".#bbbbbbb#.", ".#bbbbbbb#.", ".#bbbbbbb#.", ".#bbbbbbb#.", ".#########.", "...........", 0};
static const char *const ic_disc[] = {"...........", "...#####...", ".##bbbbb##.", "#bbbbbbbbb#", "#bbbbbbbbb#", "#bbbbbbbbb#", ".##bbbbb##.", "...#####...", "...........", 0};
static const char *const ic_poly[] = {"....##.....", "..##bb#....", "##bbbbb#...", "#bbbbbbb##.", ".#bbbbbbbb#", ".#bbbbbbb#.", "..#bbbbb#..", "..#######..", "...........", 0};
static const char *const ic_box[] = {"...#######.", "..#wwwww##.", ".#wwwww#b#.", "#######bb#.", "#ccccc#bb#.", "#ccccc#bb#.", "#ccccc#b#..", "#ccccc##...", "#######....", 0};
static const char *const ic_prism[] = {"....###....", "..##www##..", ".#wwwwwww#.", ".##wwwww##.", ".#c#####b#.", ".#ccc#bbb#.", ".#ccc#bbb#.", "..##c#b##..", "....###....", 0};
static const char *const ic_pyramid[] = {".....#.....", "....#y#....", "....#yo#...", "...#yyo#...", "...#yyoo#..", "..#yyyoo#..", "..#yyyooo#.", ".#yyyyoo##.", ".########..", 0};
static const char *const ic_ball[] = {"...#####...", "..#wwrrr#..", ".#wwrrrrr#.", "#wwrrrrrrr#", "#rrrrrrrrr#", "#rrrrrrrrr#", ".#rrrrrrr#.", "..#rrrrr#..", "...#####...", 0};
static const char *const ic_tube[] = {"..#######..", ".#wwwwwww#.", ".#########.", ".#wccccbb#.", ".#wccccbb#.", ".#wccccbb#.", ".#wccccbb#.", ".#wccccbb#.", "..#######..", 0};
static const char *const ic_cone[] = {".....#.....", "....#y#....", "....#y#....", "...#yyo#...", "...#yyo#...", "..#yyyoo#..", "..#yyyoo#..", ".#yyyyooo#.", "..#######..", 0};
static const char *const ic_hyper[] = {".#########.", ".#wwwwwww#.", "..#######..", "...#ggg#...", "...#ggg#...", "...#ggg#...", "..#ggggg#..", ".#ggggggg#.", "..#######..", 0};
static const char *const ic_mesh[] = {"...........", "..#########", "..#g.#.g#.#", ".#########.", ".#.#g.#.#..", "##########.", "#g#.#.g#...", "########...", "...........", 0};
static const char *const ic_torus[] = {"...........", "..#######..", ".#ooooooo#.", "#ooo###ooo#", "#oo#...#oo#", "#ooo###ooo#", ".#ooooooo#.", "..#######..", "...........", 0};
static const char *const ic_curve[] = {"r..........", "#.....###..", "#....#...#.", ".#..#....#.", ".#..#....#.", "..##......#", "..........#", "..........r", "...........", 0};
static const char *const ic_lines[] = {"r.........r", ".#.......#.", "..#.....#..", "...#...#...", "....#r#....", "...........", "...........", "...........", "...........", 0};
static const char *const ic_helix[] = {"..######...", ".#......#..", "..######...", ".#pppppp...", "#.......#..", ".#######...", "..pppppp#..", ".#......#..", "..######...", 0};
static const char *const ic_axis[] = {".........rr", "........rrr", ".......#.r.", "......#....", ".....#.....", "....#......", "...#.......", ".w#........", "ww.........", 0};
static const char *const ic_bones[] = {".##........", "#ww#.......", "#www#......", ".##ww#..##.", "...#ww##ww#", "....#wwwww#", ".....#www#.", "......###..", "...........", 0};
static const char *const ic_lamp[] = {"....###....", "...#yyy#...", "..#ywyyy#..", "..#yyyyy#..", "..#yyyyy#..", "...#yyy#...", "...#sss#...", "...#sss#...", "....###....", 0};
static const char *const ic_spot[] = {".###.......", ".#ss#......", ".#sss#y....", "..#ss#yy...", "...##yyyy..", "....yyyyyy.", "....yyyyyyy", ".....yyyyy.", "......yyy..", 0};
static const char *const ic_sun[] = {".....o.....", ".o.......o.", "...#####...", "..#yyyyy#..", "o.#yyyyy#.o", "..#yyyyy#..", "...#####...", ".o.......o.", ".....o.....", 0};
static const char *const ic_camera[] = {"...........", "..###......", "###########", "#ssssssssr#", "#ss###ssss#", "#s#cwc#sss#", "#s#ccc#sss#", "#ss###ssss#", "###########", 0};
static const char *const ic_map[] = {"...........", "###########", "#rrwwrrwwr#", "#rrwwrrwwr#", "#wwrrwwrrw#", "#wwrrwwrrw#", "#rrwwrrwwr#", "###########", "...........", 0};
static const char *const ic_land[] = {"...........", "....#......", "...#w#..#..", "...#w#.#w#.", "..#nnn##n#.", ".#nnnnnnnn#", "#ggnngggng#", "#ggggggggg#", "###########", 0};
static const char *const ic_tree[] = {"...#####...", ".##ggggg##.", "#ggggggggg#", "#ggggggggg#", ".##ggggg##.", "...##n##...", "....#n#....", "....#n#....", "....###....", 0};
static const char *const ic_offset[] = {"...........", "..#######..", ".#bbbbb#p#.", ".#bbbbb#pp#", ".#bbbbb#pp#", ".#bbbbb#pp#", ".#######p#.", "...######..", "...........", 0};

const char *const *const tool_pictures[] = { /* in the order of the tools in main3.c */
    ic_select, ic_move, ic_turn, ic_size, ic_stretch, ic_skew, ic_mirror, ic_bend, ic_twist, ic_magnet, ic_reach, ic_cursor, ic_rect, ic_disc, ic_poly, ic_box, ic_prism, ic_pyramid, ic_ball, ic_tube, ic_cone, ic_hyper, ic_mesh, ic_torus, ic_curve, ic_lines, ic_helix, ic_axis, ic_bones, ic_lamp, ic_spot, ic_sun, ic_camera, ic_map, ic_land, ic_tree, ic_offset};

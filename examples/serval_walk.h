// Shared by Effects and Fireflies. Right-facing, on a 32-pixel canvas.
// A hind paw lands one beat ahead of its forepaw. The opposite side
// follows half a cycle later. Raise the torso on the passing beats,
// keeping the supporting paws on the last scanline.
#ifndef SERVAL_WALK_H
#define SERVAL_WALK_H
enum { LEGS_STAND, WALK_FRAMES = 8, LEG_POSES = WALK_FRAMES + 1 };
static const u8 walk_lift[LEG_POSES] = {0, 0, 1, 1, 0, 0, 1, 1, 0};
static const char* const serval_legs[LEG_POSES][9] = {
    {"....KOKSSKKKKKKKKKKKKKKSSK......", "....KDKKSOKSSK.....KSOKSSK......",
     "....KOKKSOKSSK.....KSOKSSK......", "....KDKKSOKSSK.....KSOKSSK......",
     "....KDK.KSOKSK.....KSOKSK.......", ".....K..KSOKSK.....KSOKSK.......",
     "........KDSKDK.....KDSKDK.......", "........KKKKKK.....KKKKKK......."},
    {"....KOK.KSOKKKKKKKKKKSKSOKK.....", "...KDK.KKSOKK......KKSKKSOK.....",
     "...KOKKKKDOK.......KSKKKDOKK....", "..KDK.KSKSOK......KKSK.KKSOKK...",
     ".KOK..KSKSOKK.....KSKK..KKSOKK..", ".K....KSKKSOKK...KKSK....KKSOK..",
     "......KKKKKWWKK..KSKK.....KWWKK.", "..........KKKKK..KKKK.....KKKKK.",
     "................................"},
    {"....KOK.KSOKKKKKKKKKKSKSOK......", "...KDK.KKSOKK.......KSKSOKK.....",
     "...KOK.KDOKK........KSKKDOK.....", "..KDK..KSOK........KKSKKSOKK....",
     "..KOK..KSOKK......KKSKKKKSOK....", "..K....KSOKK.....KKSKK..KSOK....",
     ".......KKSOK....KKSKK...KSOKK...", "........KWWKK...KKKKK...KKWWK...",
     "........KKKKK............KKKK..."},
    {"....KOKKKSOKKKKKKKKKKSKSOK......", "....KDKKSOKKK.......KKKSOK......",
     "...KOKKKDOKSK........KKDOK......", "...KDKKSOKKSKK......KKKSOKK.....",
     "...KOKKSOKKKSKK....KKSKKSOK.....", "...K..KSOK.KKSKK...KKKKKSOK.....",
     "......KSOKK.KKKK.......KSOK.....", "......KKWWK............KWWK.....",
     ".......KKKK............KKKK....."},
    {"....KOKKKSOKKKKKKKKKKSKSOK......", "....KDKKSOKKK.......KKKSOK......",
     "....KKKDOKKSKK.......KKDOK......", "....KKSOKKKKSK.......KKSOK......",
     "...KOKSOK..KSKK......KSOKKK.....", "....KKSOK..KKSKKK....KSOKKK.....",
     ".....KWWK...KKKSKK...KWWK.......", ".....KKKK.....KKKK...KKKK.......",
     "................................"},
    {"....KOKKKSOKKKKKKKKKKSKSOK......", "....KKKKSOKKK.......KKKSOK......",
     "....KKDOKKKSK........KDOKK......", "....KSOKK.KSK.......KKSOKK......",
     "....KSOK..KSKK......KSOKKKK.....", "....KWWK..KKSKK....KKSOKKSK.....",
     "....KKKK...KKSKK...KWWKKKSKK....", "............KKKK...KKKK.KKKK....",
     "................................"},
    {"....KOKKKSOKKKKKKKKKKSKSOK......", "....KDKKSOKKK.......KSKSOK......",
     "....KOKDOKKKK.......KKKDOK......", "....KDKSOKSK.........KKSOK......",
     "...KOKKWWKKK........KKSOKK......", "....K.KKKKKKK......KKSOKK.......",
     ".........KKSK.....KKWWKKKK......", "..........KSKK....KKKKKKSKK.....",
     "..........KKKK.........KKKK....."},
    {"....KOK.KSOKKKKKKKKKKSKSOKK.....", "....KDK.KSOKK.......KSKKSOK.....",
     "...KOK..KDOK........KSKKDOK.....", "...KDK..KSOKK.......KSKKSOK.....",
     "..KOK...KKSOKK......KKKWWKK.....", "...K....KKKWWKK......KKKKK......",
     "........KSKKKKK......KSK........", "........KKSKK........KSKK.......",
     ".........KKKK........KKKK......."},
    {"....KOK.KSOKKKKKKKKKKSKSOKK.....", "...KDK..KSOKK.......KSKKSOKKK...",
     "...KOK.KKDOKK.......KSKKKKDOK...", "..KDK..KKKSOK......KKSK..KSOK...",
     "..KOK..KSKSOKK.....KSKK..KWWK...", "..K....KSKKSOKKK...KSK...KKKK...",
     ".......KSKKKKWWKK..KSKK.........", ".......KKKK.KKKKK..KKKK.........",
     "................................"}};
#endif

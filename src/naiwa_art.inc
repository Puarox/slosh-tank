// Master pixel art for the Naiwa, 18 by 22 crisp pixels, facing LEFT.
// Hand-placed palette and shading: a golden pear body, oversized green-ringed
// eye, warm cream tummy, slender golden forearm and two dark little hands.
// This file is included only by naiwa_renderer.cpp.
static constexpr int kNaiwaArtWidth = 18;
static constexpr int kNaiwaArtHeight = 22;
static constexpr char kNaiwaArt[kNaiwaArtHeight][kNaiwaArtWidth + 1] = {
    ".......#####......",
    ".....#eEeegs#.....",
    "....#yEwpeggs#....",
    "...#yheppeyggs#...",
    "..#yhyseeyyggs#...",
    "..#ddsyyyyyyggs#..",
    "...#yyyyyyyyggs#..",
    "....#yyyyyyyggs#..",
    "....#yyyyyyyyggs#.",
    "....#LLyyyyyyggs#.",
    "...#LLCyyyyhygggs#",
    "...#LLCCcyhhygggs#",
    "..#CLLCCcyhhyyggs#",
    "..#CLCCcyhhyygggd#",
    ".#CCLCCyhhyyygggd#",
    ".###CC###yyyggsgd#",
    "#Tt#C#Ttt#ygggssd#",
    "#tr#C#trr#gggsssd#",
    ".##cC#tTt#bbggssd#",
    ".#bccC###bbggssd#.",
    "..#bcccccBggsss#..",
    "...############...",
};

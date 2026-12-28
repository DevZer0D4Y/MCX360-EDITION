package com.devz.mc360;

/**
 * Which picture each item shows: tile numbers in the game's terrain.png
 * (blocks) and gui/items.png (items), counted 16 to a row.
 */
final class ItemIcons {
    private ItemIcons() { }

    /** Blocks shown as a cube: id, top tile, side tile. */
    private static final int[][] CUBES = {
        {1, 1, 1}, {2, 0, 3}, {3, 2, 2}, {4, 16, 16}, {5, 4, 4}, {7, 17, 17}, {8, 205, 205},
        {9, 205, 205}, {10, 237, 237}, {11, 237, 237}, {12, 18, 18}, {13, 19, 19}, {14, 32, 32},
        {15, 33, 33}, {16, 34, 34}, {17, 21, 20}, {18, 52, 52}, {19, 48, 48}, {20, 49, 49},
        {21, 160, 160}, {22, 144, 144}, {23, 62, 46}, {24, 176, 192}, {25, 74, 74},
        {29, 106, 108}, {33, 107, 108}, {35, 64, 64}, {41, 23, 23}, {42, 22, 22}, {43, 6, 5}, {45, 7, 7},
        {46, 9, 8}, {47, 4, 35}, {48, 36, 36}, {49, 37, 37}, {52, 65, 65}, {54, 25, 27},
        {56, 50, 50}, {57, 24, 24}, {58, 43, 59}, {60, 86, 2}, {61, 62, 44}, {62, 62, 61},
        {73, 51, 51}, {74, 51, 51}, {79, 67, 67}, {80, 66, 66}, {81, 69, 70}, {82, 72, 72},
        {84, 75, 74}, {86, 102, 119}, {87, 103, 103}, {88, 104, 104}, {89, 105, 105},
        {91, 102, 120}, {95, 25, 27}, {97, 1, 1}, {98, 54, 54}, {99, 126, 126}, {100, 125, 125},
        {103, 137, 136}, {110, 78, 77}, {112, 224, 224}, {116, 166, 182}, {120, 158, 159},
        {121, 175, 175}, {123, 211, 211}, {124, 212, 212},
        // Not full blocks, but clear enough this way.
        {44, 6, 5}, {53, 4, 4}, {67, 16, 16}, {108, 7, 7}, {109, 54, 54}, {114, 224, 224},
        {70, 1, 1}, {72, 4, 4}, {78, 66, 66}, {85, 4, 4}, {107, 4, 4}, {113, 224, 224},
    };

    /** Blocks shown flat: id, tile. */
    private static final int[][] FLAT = {
        {6, 15}, {27, 179}, {28, 195}, {30, 11}, {31, 39}, {32, 55}, {37, 13}, {38, 12},
        {39, 29}, {40, 28}, {50, 80}, {51, 31}, {65, 83}, {66, 128}, {69, 96}, {75, 99},
        {76, 99}, {77, 1}, {96, 84}, {101, 85}, {102, 49}, {106, 143}, {111, 76}, {122, 167},
    };

    /** Items: first id, then their tiles in order. */
    private static final int[][] ITEMS = {
        {256, 82, 98, 114, 5, 10, 21, 37, 7, 55, 23, 39, 66, 64, 80, 96, 112, 65, 81, 97, 113,
            67, 83, 99, 115, 53, 71, 72, 68, 84, 100, 116, 8, 24, 40, 128, 129, 130, 131, 132,
            9, 25, 41,
            0, 16, 32, 48, 1, 17, 33, 49, 2, 18, 34, 50, 3, 19, 35, 51, 4, 20, 36, 52,
            6, 87, 88, 26, 11, 42, 43, 74, 75, 76, 135, 104, 44, 56, 14, 136, 103, 77, 22, 57,
            27, 58, 59, 30, 151, 167, 12, 54, 69, 70, 73, 89, 90, 78, 28, 13, 29, 45, 86, 92,
            60, 93, 109, 61, 62, 105, 106, 121, 122, 91, 107, 108, 123, 124, 125, 140, 140,
            139, 138, 157, 173, 172, 156, 155, 137, 153, 171, 46},
        {2256, 240, 241, 242, 243, 244, 245, 246, 247, 248, 249, 250, 251},
    };

    /** Uses before an item breaks, by id (0: no wear). */
    private static final int[][] USES = {
        {250, 256, 257, 258, 267, 292}, {59, 268, 269, 270, 271, 290},
        {131, 272, 273, 274, 275, 291}, {1561, 276, 277, 278, 279, 293},
        {32, 283, 284, 285, 286, 294}, {64, 259, 346}, {384, 261}, {238, 359},
        {55, 298}, {80, 299}, {75, 300}, {65, 301}, {165, 302, 306}, {240, 303, 307},
        {225, 304, 308}, {195, 305, 309}, {363, 310}, {528, 311}, {495, 312}, {429, 313},
        {77, 314}, {112, 315}, {105, 316}, {91, 317},
    };

    private static final int[] TOP = new int[256], SIDE = new int[256], FLAT_TILE = new int[256];
    private static final short[] ITEM = new short[2400], MAX_USES = new short[2400];
    static {
        java.util.Arrays.fill(TOP, -1);
        java.util.Arrays.fill(FLAT_TILE, -1);
        java.util.Arrays.fill(ITEM, (short) -1);
        for (int[] c : CUBES) { TOP[c[0]] = c[1]; SIDE[c[0]] = c[2]; }
        for (int[] f : FLAT) FLAT_TILE[f[0]] = f[1];
        for (int[] run : ITEMS) {
            for (int i = 1; i < run.length; i++) ITEM[run[0] + i - 1] = (short) run[i];
        }
        for (int[] u : USES) for (int i = 1; i < u.length; i++) MAX_USES[u[i]] = (short) u[0];
    }

    /** Tile of a block's top (0) or side (1), or -1 if it isn't shown as a cube. */
    static int cube(int id, int damage, int face) {
        if (id < 1 || id > 255 || TOP[id] < 0) return -1;
        switch (id) {
            case 17: {
                int[] bark = {20, 116, 117, 153};
                return face == 0 ? 21 : bark[damage & 3];
            }
            case 18: {
                int[] leaves = {52, 132, 52, 196};
                return leaves[damage & 3];
            }
            case 24:
                return face == 0 ? 176 : damage == 1 ? 229 : damage == 2 ? 230 : 192;
            case 35: {
                int color = damage & 15;
                if (color == 0) return 64;
                int inverse = ~color & 15;
                return 113 + ((inverse & 8) >> 3) + (inverse & 7) * 16;
            }
            case 43: case 44: {
                int[] top = {6, 176, 4, 16, 7, 54}, side = {5, 192, 4, 16, 7, 54};
                int kind = (damage & 7) < 6 ? damage & 7 : 0;
                return face == 0 ? top[kind] : side[kind];
            }
            case 97: {
                int[] stone = {1, 16, 54};
                return stone[Math.min(damage & 3, 2)];
            }
            case 98: {
                int[] brick = {54, 100, 101, 213};
                return brick[damage & 3];
            }
            default:
                return face == 0 ? TOP[id] : SIDE[id];
        }
    }

    /** Blocks lower than a full cube: height of the drawn block, 0 to 1. */
    static float height(int id) {
        switch (id) {
            case 44: return 0.5f;
            case 70: case 72: case 78: return 0.125f;
            default: return 1f;
        }
    }

    /** Tile in terrain.png of a block drawn flat, or -1. */
    static int flatBlock(int id, int damage) {
        if (id < 1 || id > 255) return -1;
        if (id == 6) {
            int[] saplings = {15, 63, 79, 30};
            return saplings[damage & 3];
        }
        if (id == 31) return damage == 2 ? 56 : damage == 0 ? 55 : 39;
        return FLAT_TILE[id];
    }

    /** Tile in items.png, or -1. */
    static int item(int id, int damage) {
        if (id < 256 || id >= ITEM.length) return -1;
        if (id == 351) return 78 + (damage & 7) * 16 + ((damage & 15) >> 3);
        if (id == 373 && (damage & 0x4000) != 0) return 154;
        return ITEM[id];
    }

    /** A colour to multiply the picture with (grass, leaves and such are grey), or white. */
    static int tint(int id, int damage, boolean top) {
        switch (id) {
            case 2: return top ? 0xFF7CBD6B : 0xFFFFFFFF;
            case 18:
                return (damage & 3) == 1 ? 0xFF619961 : (damage & 3) == 2 ? 0xFF80A755 : 0xFF48B518;
            case 31: return damage == 0 ? 0xFFFFFFFF : 0xFF7CBD6B;
            case 106: return 0xFF48B518;
            case 111: return 0xFF208030;
            default: return 0xFFFFFFFF;
        }
    }

    /** Wear from 0 (new) to 1 (about to break), or -1 if it shows none. */
    static float wear(int id, int damage) {
        int uses = id >= 0 && id < MAX_USES.length ? MAX_USES[id] : 0;
        return uses == 0 || damage <= 0 ? -1f : Math.min(1f, damage / (float) uses);
    }
}

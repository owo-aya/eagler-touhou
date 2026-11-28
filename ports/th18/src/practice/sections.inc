// From touhouworldcup/thprac 18b8f49 (MIT). See portable/licenses/thprac.txt.
enum Section {
    TH18_ST1_MID1 = 1,
    TH18_ST1_BOSS1 = 2,
    TH18_ST1_BOSS2 = 3,
    TH18_ST1_BOSS3 = 4,
    TH18_ST1_BOSS4 = 5,
    TH18_ST2_MID1 = 6,
    TH18_ST2_BOSS1 = 7,
    TH18_ST2_BOSS2 = 8,
    TH18_ST2_BOSS3 = 9,
    TH18_ST2_BOSS4 = 10,
    TH18_ST2_BOSS5 = 11,
    TH18_ST3_MID1 = 12,
    TH18_ST3_BOSS1 = 13,
    TH18_ST3_BOSS2 = 14,
    TH18_ST3_BOSS3 = 15,
    TH18_ST3_BOSS4 = 16,
    TH18_ST3_BOSS5 = 17,
    TH18_ST3_BOSS6 = 18,
    TH18_ST4_MID1 = 19,
    TH18_ST4_BOSS1 = 20,
    TH18_ST4_BOSS2 = 21,
    TH18_ST4_BOSS3 = 22,
    TH18_ST4_BOSS4 = 23,
    TH18_ST4_BOSS5 = 24,
    TH18_ST4_BOSS6 = 25,
    TH18_ST5_MID1 = 26,
    TH18_ST5_BOSS1 = 27,
    TH18_ST5_BOSS2 = 28,
    TH18_ST5_BOSS3 = 29,
    TH18_ST5_BOSS4 = 30,
    TH18_ST5_BOSS5 = 31,
    TH18_ST5_BOSS6 = 32,
    TH18_ST5_BOSS7 = 33,
    TH18_ST6_MID1 = 34,
    TH18_ST6_BOSS1 = 35,
    TH18_ST6_BOSS2 = 36,
    TH18_ST6_BOSS3 = 37,
    TH18_ST6_BOSS4 = 38,
    TH18_ST6_BOSS5 = 39,
    TH18_ST6_BOSS6 = 40,
    TH18_ST6_BOSS7 = 41,
    TH18_ST6_BOSS8 = 42,
    TH18_ST6_BOSS9 = 43,
    TH18_ST6_BOSS10 = 44,
    TH18_ST7_MID1 = 45,
    TH18_ST7_MID2 = 46,
    TH18_ST7_MID3 = 47,
    TH18_ST7_END_NS1 = 48,
    TH18_ST7_END_S1 = 49,
    TH18_ST7_END_NS2 = 50,
    TH18_ST7_END_S2 = 51,
    TH18_ST7_END_NS3 = 52,
    TH18_ST7_END_S3 = 53,
    TH18_ST7_END_NS4 = 54,
    TH18_ST7_END_S4 = 55,
    TH18_ST7_END_NS5 = 56,
    TH18_ST7_END_S5 = 57,
    TH18_ST7_END_NS6 = 58,
    TH18_ST7_END_S6 = 59,
    TH18_ST7_END_NS7 = 60,
    TH18_ST7_END_S7 = 61,
    TH18_ST7_END_NS8 = 62,
    TH18_ST7_END_S8 = 63,
    TH18_ST7_END_S9 = 64,
    TH18_ST7_END_S10 = 65,
};
constexpr int chapters[] = {5, 5, 6, 8, 9, 5, 11};
constexpr SectionInfo sections[] = {
    {1, 15, 0, false, 0}, // TH18_ST1_MID1
    {1, 15, 0, true, 1}, // TH18_ST1_BOSS1
    {1, 15, 0, false, 1}, // TH18_ST1_BOSS2
    {1, 15, 0, false, 1}, // TH18_ST1_BOSS3
    {1, 15, 0, false, 1}, // TH18_ST1_BOSS4
    {2, 15, 0, false, 0}, // TH18_ST2_MID1
    {2, 15, 0, true, 1}, // TH18_ST2_BOSS1
    {2, 15, 0, false, 1}, // TH18_ST2_BOSS2
    {2, 15, 0, false, 1}, // TH18_ST2_BOSS3
    {2, 15, 0, false, 1}, // TH18_ST2_BOSS4
    {2, 15, 0, false, 1}, // TH18_ST2_BOSS5
    {3, 15, 0, false, 0}, // TH18_ST3_MID1
    {3, 15, 0, true, 1}, // TH18_ST3_BOSS1
    {3, 15, 0, false, 1}, // TH18_ST3_BOSS2
    {3, 15, 0, false, 1}, // TH18_ST3_BOSS3
    {3, 15, 0, false, 1}, // TH18_ST3_BOSS4
    {3, 15, 0, false, 1}, // TH18_ST3_BOSS5
    {3, 15, 0, false, 1}, // TH18_ST3_BOSS6
    {4, 15, 0, false, 0}, // TH18_ST4_MID1
    {4, 15, 0, true, 1}, // TH18_ST4_BOSS1
    {4, 15, 0, false, 1}, // TH18_ST4_BOSS2
    {4, 15, 0, false, 1}, // TH18_ST4_BOSS3
    {4, 15, 0, false, 1}, // TH18_ST4_BOSS4
    {4, 15, 0, false, 1}, // TH18_ST4_BOSS5
    {4, 15, 0, false, 1}, // TH18_ST4_BOSS6
    {5, 15, 0, false, 0}, // TH18_ST5_MID1
    {5, 15, 0, true, 1}, // TH18_ST5_BOSS1
    {5, 15, 0, false, 1}, // TH18_ST5_BOSS2
    {5, 15, 0, false, 1}, // TH18_ST5_BOSS3
    {5, 15, 0, false, 1}, // TH18_ST5_BOSS4
    {5, 15, 0, false, 1}, // TH18_ST5_BOSS5
    {5, 15, 0, false, 1}, // TH18_ST5_BOSS6
    {5, 15, 0, false, 1}, // TH18_ST5_BOSS7
    {6, 15, 0, false, 0}, // TH18_ST6_MID1
    {6, 15, 0, true, 1}, // TH18_ST6_BOSS1
    {6, 15, 0, false, 1}, // TH18_ST6_BOSS2
    {6, 15, 0, false, 1}, // TH18_ST6_BOSS3
    {6, 15, 0, false, 1}, // TH18_ST6_BOSS4
    {6, 15, 0, false, 1}, // TH18_ST6_BOSS5
    {6, 15, 0, false, 1}, // TH18_ST6_BOSS6
    {6, 15, 0, false, 1}, // TH18_ST6_BOSS7
    {6, 15, 0, false, 1}, // TH18_ST6_BOSS8
    {6, 15, 0, false, 1}, // TH18_ST6_BOSS9
    {6, 15, 3, false, 1}, // TH18_ST6_BOSS10
    {7, 16, 0, true, 0}, // TH18_ST7_MID1
    {7, 16, 0, false, 0}, // TH18_ST7_MID2
    {7, 16, 0, false, 0}, // TH18_ST7_MID3
    {7, 16, 0, true, 1}, // TH18_ST7_END_NS1
    {7, 16, 0, false, 1}, // TH18_ST7_END_S1
    {7, 16, 0, false, 1}, // TH18_ST7_END_NS2
    {7, 16, 0, false, 1}, // TH18_ST7_END_S2
    {7, 16, 0, false, 1}, // TH18_ST7_END_NS3
    {7, 16, 0, false, 1}, // TH18_ST7_END_S3
    {7, 16, 0, false, 1}, // TH18_ST7_END_NS4
    {7, 16, 0, false, 1}, // TH18_ST7_END_S4
    {7, 16, 0, false, 1}, // TH18_ST7_END_NS5
    {7, 16, 0, false, 1}, // TH18_ST7_END_S5
    {7, 16, 0, false, 1}, // TH18_ST7_END_NS6
    {7, 16, 1, false, 1}, // TH18_ST7_END_S6
    {7, 16, 0, false, 1}, // TH18_ST7_END_NS7
    {7, 16, 0, false, 1}, // TH18_ST7_END_S7
    {7, 16, 0, false, 1}, // TH18_ST7_END_NS8
    {7, 16, 0, false, 1}, // TH18_ST7_END_S8
    {7, 16, 0, false, 1}, // TH18_ST7_END_S9
    {7, 16, 4, false, 1}, // TH18_ST7_END_S10
};

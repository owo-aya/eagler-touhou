// From touhouworldcup/thprac 18b8f49 (MIT). See portable/licenses/thprac.txt.
    void ECLStdExec(ECLHelper& ecl, unsigned int start, int std_id, int ecl_time = 0)
    {
        if (start)
            ecl.SetPos(start);
        ecl << ecl_time << 0x00140276 << 0x01ff0000 << 0x00000000 << std_id;
    }

    void ECLJump(ECLHelper& ecl, unsigned int start, unsigned int dest, int at_frame, int ecl_time = 0)
    {
        if (start)
            ecl.SetPos(start);
        else
            start = ecl.GetPos();
        ecl << ecl_time << 0x0018000C << 0x02ff0000 << 0x00000000 << dest - start << at_frame;
    }

    constexpr unsigned int st1PostMaple = 0xa750;
    constexpr unsigned int st2PostMaple = 0x90b4;
    constexpr unsigned int st3PostMaple = 0x83a0;
    constexpr unsigned int st4PostMaple = 0x5a04;
    constexpr unsigned int st5PostMaple = 0x96ec;
    constexpr unsigned int st6PostMaple = 0x7e70;
    constexpr unsigned int st7PostMaple = 0xa8fc;
    //constexpr unsigned int stdInterruptSize = 0x14;
    void THStageWarp(ECLHelper& ecl, int stage, int portion)
    {
        if (stage == 1) {
            switch (portion) {
            case 1:
                break;
            case 2:
                ECLJump(ecl, st1PostMaple, 0xab90, 60, 90);
                ECLJump(ecl, 0x6fc8, 0x7088, 0);
                break;
            case 3:
                ECLJump(ecl, st1PostMaple, 0xab90, 60, 90);
                ECLJump(ecl, 0x6fc8, 0x70bc, 0);
                break;
            case 4:
                ECLStdExec(ecl, st1PostMaple, 1, 1);
                ECLJump(ecl, 0, 0xac2c, 60, 90);
                break;
            case 5:
                ECLStdExec(ecl, st1PostMaple, 1, 1);
                ECLJump(ecl, 0, 0xac2c, 60, 90);
                ECLJump(ecl, 0x7184, 0x71f4, 0);
                break;
            default:
                break;
            }
        } else if (stage == 2) {
            switch (portion) {
            case 1:
                break;
            case 2:
                ECLJump(ecl, st2PostMaple, 0x94cc, 60, 90); // 0x9550, 0x9594, 0x9600
                ECLJump(ecl, 0x55e0, 0x5614, 0, 0);
                break;
            case 3:
                ECLJump(ecl, st2PostMaple, 0x94cc, 60, 90); // 0x9550, 0x9594, 0x9600
                ECLJump(ecl, 0x55e0, 0x56a8, 0, 0);
                break;
            case 4:
                ECLStdExec(ecl, st2PostMaple, 1, 1);
                ECLJump(ecl, 0, 0x9594, 60, 90); // 0x9550, 0x9594, 0x9600
                break;
            case 5:
                ECLStdExec(ecl, st2PostMaple, 1, 1);
                ECLJump(ecl, 0, 0x9594, 60, 90); // 0x9550, 0x9594, 0x9600
                ECLJump(ecl, 0x573c, 0x5770, 0, 0);
                break;
            default:
                break;
            }
        } else if (stage == 3) {
            switch (portion) {
            case 1:
                break;
            case 2:
                ECLJump(ecl, st3PostMaple, 0x86ec, 60, 90); // 0x8784, 0x87c8, 0x8848
                ECLJump(ecl, 0x4c34, 0x4c68, 0, 0);
                break;
            case 3:
                ECLJump(ecl, st3PostMaple, 0x86ec, 60, 90); // 0x8784, 0x87c8, 0x8848
                ECLJump(ecl, 0x4c34, 0x4cc8, 0, 0);
                break;
            case 4:
                ECLStdExec(ecl, st3PostMaple, 1, 1);
                ECLJump(ecl, 0, 0x87c8, 60, 90); // 0x8784, 0x87c8, 0x8848
                break;
            case 5:
                ECLStdExec(ecl, st3PostMaple, 1, 1);
                ECLJump(ecl, 0, 0x87c8, 60, 90); // 0x8784, 0x87c8, 0x8848
                ECLJump(ecl, 0x4d90, 0x4dd8, 0, 0);
                break;
            case 6:
                ECLStdExec(ecl, st3PostMaple, 1, 1);
                ECLJump(ecl, 0, 0x87c8, 60, 90); // 0x8784, 0x87c8, 0x8848
                ECLJump(ecl, 0x4d90, 0x4e38, 0, 0);
                break;
            default:
                break;
            }
        } else if (stage == 4) {
            switch (portion) {
            case 1:
                break;
            case 2:
                ECLJump(ecl, st4PostMaple, 0x5d50, 60, 90); // 0x5d94, 0x5dd8, 0x5e58
                ECLJump(ecl, 0x33cc, 0x3400, 0, 0);
                break;
            case 3:
                ECLJump(ecl, st4PostMaple, 0x5d50, 60, 90); // 0x5d94, 0x5dd8, 0x5e58
                ECLJump(ecl, 0x33cc, 0x3434, 0, 0);
                break;
            case 4:
                ECLJump(ecl, st4PostMaple, 0x5d50, 60, 90); // 0x5d94, 0x5dd8, 0x5e58
                ECLJump(ecl, 0x33cc, 0x3468, 0, 0);
                break;
            case 5:
                ECLStdExec(ecl, st4PostMaple, 1, 1);
                ECLJump(ecl, 0, 0x5dd8, 60, 90); // 0x5d94, 0x5dd8, 0x5e58
                break;
            case 6:
                ECLStdExec(ecl, st4PostMaple, 1, 1);
                ECLJump(ecl, 0, 0x5dd8, 60, 90); // 0x5d94, 0x5dd8, 0x5e58
                ECLJump(ecl, 0x34fc, 0x3598, 0, 0);
                break;
            case 7:
                ECLStdExec(ecl, st4PostMaple, 1, 1);
                ECLJump(ecl, 0, 0x5dd8, 60, 90); // 0x5d94, 0x5dd8, 0x5e58
                ECLJump(ecl, 0x34fc, 0x35cc, 0, 0);
                break;
            case 8:
                ECLStdExec(ecl, st4PostMaple, 1, 1);
                ECLJump(ecl, 0, 0x5dd8, 60, 90); // 0x5d94, 0x5dd8, 0x5e58
                ECLJump(ecl, 0x34fc, 0x3640, 0, 0);
                break;
            default:
                break;
            }
        } else if (stage == 5) {
            switch (portion) {
            case 1:
                ECLJump(ecl, st5PostMaple, 0x9b28, 60, 90); // 0x9b94, 0x9bd8, 0x9c58
                ecl << pair{0x4c50, 0};
                break;
            case 2:
                ECLJump(ecl, st5PostMaple, 0x9b28, 60, 90); // 0x9b94, 0x9bd8, 0x9c58
                ECLJump(ecl, 0x4c40, 0x4c88, 0, 0);
                break;
            case 3:
                ECLJump(ecl, st5PostMaple, 0x9b28, 60, 90); // 0x9b94, 0x9bd8, 0x9c58
                ECLJump(ecl, 0x4c40, 0x4cbc, 0, 0);
                break;
            case 4:
                ECLJump(ecl, st5PostMaple, 0x9b28, 60, 90); // 0x9b94, 0x9bd8, 0x9c58
                ECLJump(ecl, 0x4c40, 0x4cf0, 0, 0);
                break;
            case 5:
                ECLJump(ecl, st5PostMaple, 0x9bd8, 60, 90); // 0x9b94, 0x9bd8, 0x9c58
                ecl << pair{0x4d94, 0};
                break;
            case 6:
                ECLJump(ecl, st5PostMaple, 0x9bd8, 60, 90); // 0x9b94, 0x9bd8, 0x9c58
                ECLJump(ecl, 0x4d84, 0x4df8, 0, 0);
                break;
            case 7:
                ECLStdExec(ecl, st5PostMaple, 1, 1);
                ECLJump(ecl, 0, 0x9bd8, 60, 90); // 0x9b94, 0x9bd8, 0x9c58
                ECLJump(ecl, 0x4d84, 0x4e2c, 0, 0);
                break;
            case 8:
                ECLStdExec(ecl, st5PostMaple, 1, 1);
                ECLJump(ecl, 0, 0x9bd8, 60, 90); // 0x9b94, 0x9bd8, 0x9c58
                ECLJump(ecl, 0x4d84, 0x4e8c, 0, 0);
                break;
            case 9:
                ECLStdExec(ecl, st5PostMaple, 1, 1);
                ECLJump(ecl, 0, 0x9bd8, 60, 90); // 0x9b94, 0x9bd8, 0x9c58
                ECLJump(ecl, 0x4d84, 0x4ec0, 0, 0);
                break;
            default:
                break;
            }
        } else if (stage == 6) {
            switch (portion) {
            case 1:
                ECLJump(ecl, st6PostMaple, 0x82ac, 60, 90); // 0x8318, 0x835c, 0x83dc
                ecl << pair{0x5ca0, 0};
                break;
            case 2:
                ECLJump(ecl, st6PostMaple, 0x82ac, 60, 90); // 0x8318, 0x835c, 0x83dc
                ECLJump(ecl, 0x5c90, 0x5d0c, 0, 0);
                break;
            case 3:
                ECLJump(ecl, st6PostMaple, 0x82ac, 60, 90); // 0x8318, 0x835c, 0x83dc
                ECLJump(ecl, 0x5c90, 0x5d74, 0, 0);
                break;
            case 4:
                ECLStdExec(ecl, st6PostMaple, 1, 1);
                ECLJump(ecl, 0, 0x835c, 60, 90); // 0x8318, 0x835c, 0x83dc
                ECLJump(ecl, 0x5e3c, 0x5e7c, 0, 0);
                break;
            case 5:
                ECLStdExec(ecl, st6PostMaple, 1, 1);
                ECLJump(ecl, 0, 0x835c, 60, 90); // 0x8318, 0x835c, 0x83dc
                ECLJump(ecl, 0x5e3c, 0x5eb0, 0, 0);
                break;
            default:
                break;
            }
        } else if (stage == 7) {
            switch (portion) {
            case 1:
                ECLJump(ecl, st7PostMaple, 0xaf34, 124, 90); // 0xafa0, 0xafe4, 0xb064
                ecl << pair{0x5a18, 0};
                break;
            case 2:
                ECLJump(ecl, st7PostMaple, 0xaf34, 124, 90); // 0xafa0, 0xafe4, 0xb064
                ECLJump(ecl, 0x5a08, 0x5a50, 0, 0);
                break;
            case 3:
                ECLJump(ecl, st7PostMaple, 0xaf34, 124, 90); // 0xafa0, 0xafe4, 0xb064
                ECLJump(ecl, 0x5a08, 0x5a84, 0, 0);
                break;
            case 4:
                ECLJump(ecl, st7PostMaple, 0xaf34, 124, 90); // 0xafa0, 0xafe4, 0xb064
                ECLJump(ecl, 0x5a08, 0x5ab8, 0, 0);
                break;
            case 5:
                ECLJump(ecl, st7PostMaple, 0xaf34, 124, 90); // 0xafa0, 0xafe4, 0xb064
                ECLJump(ecl, 0x5a08, 0x5b18, 0, 0);
                break;
            case 6:
                ECLJump(ecl, st7PostMaple, 0xaf34, 124, 90); // 0xafa0, 0xafe4, 0xb064
                ECLJump(ecl, 0x5a08, 0x5b4c, 0, 0);
                break;
            case 7:
                ECLStdExec(ecl, st7PostMaple, 1, 1);
                ECLJump(ecl, 0, 0xafe4, 124, 90); // 0xafa0, 0xafe4, 0xb064
                ecl << pair{0x5bd4, 0};
                break;
            case 8:
                ECLStdExec(ecl, st7PostMaple, 1, 1);
                ECLJump(ecl, 0, 0xafe4, 124, 90); // 0xafa0, 0xafe4, 0xb064
                ECLJump(ecl, 0x5bb4, 0x5c38, 0, 0);
                break;
            case 9:
                ECLStdExec(ecl, st7PostMaple, 1, 1);
                ECLJump(ecl, 0, 0xafe4, 124, 90); // 0xafa0, 0xafe4, 0xb064
                ECLJump(ecl, 0x5bb4, 0x5c6c, 0, 0);
                break;
            case 10:
                ECLStdExec(ecl, st7PostMaple, 1, 1);
                ECLJump(ecl, 0, 0xafe4, 124, 90); // 0xafa0, 0xafe4, 0xb064
                ECLJump(ecl, 0x5bb4, 0x5ccc, 0, 0);
                break;
            case 11:
                ECLStdExec(ecl, st7PostMaple, 1, 1);
                ECLJump(ecl, 0, 0xafe4, 124, 90); // 0xafa0, 0xafe4, 0xb064
                ECLJump(ecl, 0x5bb4, 0x5d00, 0, 0);
                break;
            default:
                break;
            }
        }
    }
    void THPatch(ECLHelper& ecl, int section)
    {
        constexpr unsigned int st7BossCreateCall = 0xb064;
        constexpr unsigned int st7EndPreDialogue = 0x57cc;
        constexpr unsigned int st7EndPostDialogue = 0x585c;
        constexpr unsigned int st7bsPreDialogue = 0x718;
        constexpr unsigned int st7bsPostDialogue = 0x758;
        constexpr unsigned int st7bsPrePushSpellID = 0x80c;
        constexpr unsigned int st7bsNonSubCallOrd = 0x1174 + 0x18;
        constexpr unsigned int st7BossSpawnY = 0x56c + 0x14;

        switch (section) {
        case TH18_ST1_MID1:
            ECLStdExec(ecl, st1PostMaple, 1, 1);
            ECLJump(ecl, 0, 0xabe8, 60);
            break;
        case TH18_ST1_BOSS1:
            ECLStdExec(ecl, st1PostMaple, 1, 1);
            if (thPracParam.dlg)
                ECLJump(ecl, 0, 0xacac, 60);
            else
                ECLJump(ecl, 0, 0xacc0, 60);
            break;
        case TH18_ST1_BOSS2:
            ECLStdExec(ecl, st1PostMaple, 1, 1);
            ECLJump(ecl, 0, 0xacc0, 60);
            ecl.SetFile(2);
            ECLJump(ecl, 0x3e4, 0x4cc, 1); // Utilize Spell Practice Jump
            ecl << pair { 0x4dc, 2100 }; // Set Health
            ecl << pair { 0x4fc, (int8_t)0x31 }; // Set Spell Ordinal
            break;
        case TH18_ST1_BOSS3:
            ECLStdExec(ecl, st1PostMaple, 1, 1);
            ECLJump(ecl, 0, 0xacc0, 60);
            ecl.SetFile(2);
            ecl << pair { 0x61c, (int8_t)0x32 }; // Change Nonspell
            ecl << pair { 0x1350, (int16_t)0 } << pair { 0x147c, (int16_t)0 }; // Disable Item Drops & SE
            ecl << pair { 0x1270, (int16_t)0 }; // Disable Invincible
            ECLJump(ecl, 0x15d0, 0x1650, 0); // Skip wait
            break;
        case TH18_ST1_BOSS4:
            ECLStdExec(ecl, st1PostMaple, 1, 1);
            ECLJump(ecl, 0, 0xacc0, 60);
            ecl.SetFile(2);
            ECLJump(ecl, 0x3e4, 0x4cc, 1); // Utilize Spell Practice Jump
            ecl << pair { 0x4dc, 2200 }; // Set Health
            ecl << pair { 0x4fc, (int8_t)0x32 }; // Set Spell Ordinal
            break;

        case TH18_ST2_MID1:
            ECLStdExec(ecl, st2PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x9550, 60); // 0x9550, 0x9594, 0x9600
            break;
        case TH18_ST2_BOSS1:
            ECLStdExec(ecl, st2PostMaple, 1, 1);
            if (thPracParam.dlg)
                ECLJump(ecl, 0, 0x95ec, 60);
            else
                ECLJump(ecl, 0, 0x9600, 60); // 0x9550, 0x9594, 0x9600
            break;
        case TH18_ST2_BOSS2:
            ECLStdExec(ecl, st2PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x9600, 60); // 0x9550, 0x9594, 0x9600

            ecl.SetFile(2);
            ECLJump(ecl, 0x40c, 0x4f4, 1); // Utilize Spell Practice Jump
            ecl << pair { 0x504, 2300 }; // Set Health
            ecl << pair { 0x524, (int8_t)0x31 }; // Set Spell Ordinal
            break;
        case TH18_ST2_BOSS3:
            ECLStdExec(ecl, st2PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x9600, 60); // 0x9550, 0x9594, 0x9600

            ecl.SetFile(2);
            ecl << pair { 0x748, (int8_t)0x32 }; // Change Nonspell
            ecl << pair { 0x113c, (int16_t)0 } << pair { 0x1268, (int16_t)0 }; // Disable Item Drops & SE
            ecl << pair { 0x105c, (int16_t)0 }; // Disable Invincible
            ECLJump(ecl, 0x13bc, 0x13fc, 0); // Skip wait
            break;
        case TH18_ST2_BOSS4:
            ECLStdExec(ecl, st2PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x9600, 60); // 0x9550, 0x9594, 0x9600

            ecl.SetFile(2);
            ECLJump(ecl, 0x40c, 0x4f4, 1); // Utilize Spell Practice Jump
            ecl << pair { 0x504, 2300 }; // Set Health
            ecl << pair { 0x524, (int8_t)0x32 }; // Set Spell Ordinal
            break;
        case TH18_ST2_BOSS5:
            ECLStdExec(ecl, st2PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x9600, 60); // 0x9550, 0x9594, 0x9600

            ecl.SetFile(2);
            ECLJump(ecl, 0x40c, 0x4f4, 1); // Utilize Spell Practice Jump
            ecl << pair { 0x504, 2700 }; // Set Health
            ecl << pair { 0x524, (int8_t)0x33 }; // Set Spell Ordinal
            break;

        case TH18_ST3_MID1:
            ECLStdExec(ecl, st3PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x8784, 60); // 0x8784, 0x87c8, 0x8848
            ecl.SetFile(3);
            ecl << pair { 0x324, (int16_t)100 };
            ecl.SetPos(0x400);
            ecl << 0 << 0x001401ff << 0x01ff0000 << 0 << 13000;
            ECLJump(ecl, 0, 0x47c, 0);
            break;
        case TH18_ST3_BOSS1:
            ECLStdExec(ecl, st3PostMaple, 1, 1);
            if (thPracParam.dlg)
                ECLJump(ecl, 0, 0x8834, 60);
            else
                ECLJump(ecl, 0, 0x8848, 60); // 0x8784, 0x87c8, 0x8848
            break;
        case TH18_ST3_BOSS2:
            ECLStdExec(ecl, st3PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x8848, 60); // 0x8784, 0x87c8, 0x8848

            ecl.SetFile(2);
            ECLJump(ecl, 0x46c, 0x554, 1); // Utilize Spell Practice Jump
            ecl << pair { 0x564, 2800 }; // Set Health
            ecl << pair { 0x584, (int8_t)0x31 }; // Set Spell Ordinal
            break;
        case TH18_ST3_BOSS3:
            ECLStdExec(ecl, st3PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x8848, 60); // 0x8784, 0x87c8, 0x8848

            ecl.SetFile(2);
            ecl << pair { 0x7c8, (int8_t)0x32 }; // Change Nonspell
            ecl << pair { 0x14cc, (int16_t)30 }; // Disable Invincible
            ecl << pair { 0x15ac, (int16_t)0 } << pair { 0x16d8, (int16_t)0 }; // Disable Item Drops & SE
            ecl << pair { 0x183c, (int16_t)0 };
            break;
        case TH18_ST3_BOSS4:
            ECLStdExec(ecl, st3PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x8848, 60); // 0x8784, 0x87c8, 0x8848

            ecl.SetFile(2);
            ECLJump(ecl, 0x46c, 0x554, 1); // Utilize Spell Practice Jump
            ecl << pair { 0x564, 2800 }; // Set Health
            ecl << pair { 0x584, (int8_t)0x32 }; // Set Spell Ordinal
            break;
        case TH18_ST3_BOSS5:
            ECLStdExec(ecl, st3PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x8848, 60); // 0x8784, 0x87c8, 0x8848

            ecl.SetFile(2);
            ecl << pair { 0x7c8, (int8_t)0x33 }; // Change Nonspell
            ecl << pair { 0x24f4, (int16_t)30 }; // Disable Invincible
            ecl << pair { 0x25d4, (int16_t)0 } << pair { 0x2700, (int16_t)0 }; // Disable Item Drops & SE
            ecl << pair { 0x2864, (int16_t)0 };
            break;
        case TH18_ST3_BOSS6:
            ECLStdExec(ecl, st3PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x8848, 60); // 0x8784, 0x87c8, 0x8848

            ecl.SetFile(2);
            ECLJump(ecl, 0x46c, 0x554, 1); // Utilize Spell Practice Jump
            ecl << pair { 0x564, 2600 }; // Set Health
            ecl << pair { 0x584, (int8_t)0x33 }; // Set Spell Ordinal
            break;

        case TH18_ST4_MID1:
            ECLStdExec(ecl, st4PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x5d94, 60); // 0x5d94, 0x5dd8, 0x5e58
            break;
        case TH18_ST4_BOSS1:
            ECLStdExec(ecl, st4PostMaple, 1, 1);
            if (thPracParam.dlg)
                ECLJump(ecl, 0, 0x5e44, 60); // 0x5d94, 0x5dd8, 0x5e58
            else
                ECLJump(ecl, 0, 0x5e58, 60); // 0x5d94, 0x5dd8, 0x5e58
            break;
        case TH18_ST4_BOSS2:
            ECLStdExec(ecl, st4PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x5e58, 60); // 0x5d94, 0x5dd8, 0x5e58

            ecl.SetFile(2);
            ECLJump(ecl, 0x3fc, 0x4e4, 1); // Utilize Spell Practice Jump
            ecl << pair { 0x4f4, 3400 }; // Set Health
            ecl << pair { 0x514, (int8_t)0x31 }; // Set Spell Ordinal
            break;
        case TH18_ST4_BOSS3:
            ECLStdExec(ecl, st4PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x5e58, 60); // 0x5d94, 0x5dd8, 0x5e58

            ecl.SetFile(2);
            ecl << pair { 0x758, (int8_t)0x32 }; // Change Nonspell
            ecl << pair { 0x12b4, (int16_t)30 }; // Disable Invincible
            ecl << pair { 0x1394, (int16_t)0 } << pair { 0x14c0, (int16_t)0 }; // Disable Item Drops & SE
            ecl << pair { 0x1624, (int16_t)0 };
            break;
        case TH18_ST4_BOSS4:
            ECLStdExec(ecl, st4PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x5e58, 60); // 0x5d94, 0x5dd8, 0x5e58

            ecl.SetFile(2);
            ECLJump(ecl, 0x3fc, 0x4e4, 1); // Utilize Spell Practice Jump
            ecl << pair { 0x4f4, 3400 }; // Set Health
            ecl << pair { 0x514, (int8_t)0x32 }; // Set Spell Ordinal
            break;
        case TH18_ST4_BOSS5:
            ECLStdExec(ecl, st4PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x5e58, 60); // 0x5d94, 0x5dd8, 0x5e58

            ecl.SetFile(2);
            ecl << pair { 0x758, (int8_t)0x33 }; // Change Nonspell
            ecl << pair { 0x20e0, (int16_t)30 }; // Disable Invincible
            ecl << pair { 0x21c0, (int16_t)0 } << pair { 0x22ec, (int16_t)0 }; // Disable Item Drops & SE
            ecl << pair { 0x2450, (int16_t)0 };
            break;
        case TH18_ST4_BOSS6:
            ECLStdExec(ecl, st4PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x5e58, 60); // 0x5d94, 0x5dd8, 0x5e58

            ecl.SetFile(2);
            ECLJump(ecl, 0x3fc, 0x4e4, 1); // Utilize Spell Practice Jump
            ecl << pair { 0x4f4, 4800 }; // Set Health
            ecl << pair { 0x514, (int8_t)0x33 }; // Set Spell Ordinal
            break;

        case TH18_ST5_MID1:
            ECLJump(ecl, st5PostMaple, 0x9b94, 60); // 0x9b94, 0x9bd8, 0x9c58
            ecl.SetFile(3);
            ecl << pair { 0x324, (int16_t)100 };
            ecl.SetPos(0x3ac);
            ecl << 0 << 0x002401ff << 0x01ff0000 << 0 << 13000;
            break;
        case TH18_ST5_BOSS1:
            ECLStdExec(ecl, st5PostMaple, 1, 1);
            if (thPracParam.dlg)
                ECLJump(ecl, 0, 0x9c44, 60); // 0x9b94, 0x9bd8, 0x9c58
            else {
                ECLJump(ecl, 0, 0x9c58, 60); // 0x9b94, 0x9bd8, 0x9c58
                ECLJump(ecl, 0x4a44, 0x4a94, 3);
            }
            break;
        case TH18_ST5_BOSS2:
            ECLStdExec(ecl, st5PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x9c58, 60); // 0x9b94, 0x9bd8, 0x9c58
            ECLJump(ecl, 0x4a44, 0x4a94, 3);

            ecl.SetFile(2);
            ECLJump(ecl, 0x430, 0x518, 1); // Utilize Spell Practice Jump
            ecl << pair { 0x528, 3200 }; // Set Health
            ecl << pair { 0x548, (int8_t)0x31 }; // Set Spell Ordinal
            break;
        case TH18_ST5_BOSS3:
            ECLStdExec(ecl, st5PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x9c58, 60); // 0x9b94, 0x9bd8, 0x9c58
            ECLJump(ecl, 0x4a44, 0x4a94, 3);

            ecl.SetFile(2);
            ecl << pair { 0x890, (int8_t)0x32 }; // Change Nonspell
            ecl << pair { 0x10b0, (int16_t)30 }; // Disable Invincible
            ecl << pair { 0x1190, (int16_t)0 } << pair { 0x12bc, (int16_t)0 }; // Disable Item Drops & SE
            ecl << pair { 0x13f4, (int16_t)0 };
            break;
        case TH18_ST5_BOSS4:
            ECLStdExec(ecl, st5PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x9c58, 60); // 0x9b94, 0x9bd8, 0x9c58
            ECLJump(ecl, 0x4a44, 0x4a94, 3);

            ecl.SetFile(2);
            ECLJump(ecl, 0x430, 0x518, 1); // Utilize Spell Practice Jump
            ecl << pair { 0x528, 3200 }; // Set Health
            ecl << pair { 0x548, (int8_t)0x32 }; // Set Spell Ordinal
            break;
        case TH18_ST5_BOSS5:
            ECLStdExec(ecl, st5PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x9c58, 60); // 0x9b94, 0x9bd8, 0x9c58
            ECLJump(ecl, 0x4a44, 0x4a94, 3);

            ecl.SetFile(2);
            ecl << pair { 0x890, (int8_t)0x33 }; // Change Nonspell
            ecl << pair { 0x1b9c, (int16_t)30 }; // Disable Invincible
            ecl << pair { 0x1c7c, (int16_t)0 } << pair { 0x1da8, (int16_t)0 }; // Disable Item Drops & SE
            ecl << pair { 0x1f0c, (int16_t)0 };
            break;
        case TH18_ST5_BOSS6:
            ECLStdExec(ecl, st5PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x9c58, 60); // 0x9b94, 0x9bd8, 0x9c58
            ECLJump(ecl, 0x4a44, 0x4a94, 3);

            ecl.SetFile(2);
            ECLJump(ecl, 0x430, 0x518, 1); // Utilize Spell Practice Jump
            ecl << pair { 0x528, 3000 }; // Set Health
            ecl << pair { 0x548, (int8_t)0x33 }; // Set Spell Ordinal
            break;
        case TH18_ST5_BOSS7:
            ECLStdExec(ecl, st5PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x9c58, 60); // 0x9b94, 0x9bd8, 0x9c58
            ECLJump(ecl, 0x4a44, 0x4a94, 3);

            ecl.SetFile(2);
            ECLJump(ecl, 0x430, 0x518, 1); // Utilize Spell Practice Jump
            ecl << pair { 0x528, 4500 }; // Set Health
            ecl << pair { 0x548, (int8_t)0x34 }; // Set Spell Ordinal
            break;

        case TH18_ST6_MID1:
            ECLStdExec(ecl, st6PostMaple, 1, 1);
            ECLJump(ecl, 0, 0x8318, 60); // 0x8318, 0x835c, 0x83dc
            ecl.SetFile(3);
            ecl << pair { 0x324, (int16_t)100 };
            ecl.SetPos(0x3ac);
            ecl << 0 << 0x002401ff << 0x01ff0000 << 0 << 14000;
            break;
        case TH18_ST6_BOSS1:
            ECLStdExec(ecl, st6PostMaple, 2, 1);
            if (thPracParam.dlg) {
                ECLJump(ecl, 0, 0x83c8, 60);
            } else {
                ECLJump(ecl, 0, 0x83dc, 60); // 0x8318, 0x835c, 0x83dc
                ECLJump(ecl, 0x5a94, 0x5ae4, 3); // Skip dialogue
                ecl.SetFile(2);
                ECLJump(ecl, 0x488, 0x504, 2); // Skip dialogue
            }
            break;
        case TH18_ST6_BOSS2:
            ECLStdExec(ecl, st6PostMaple, 2, 1);
            ECLJump(ecl, 0, 0x83dc, 60); // 0x8318, 0x835c, 0x83dc
            ECLJump(ecl, 0x5a94, 0x5ae4, 3);

            ecl.SetFile(2);
            ECLJump(ecl, 0x488, 0x504, 2); // Skip dialogue
            ECLJump(ecl, 0x5d8, 0x6c0, 2); // Utilize Spell Practice Jump
            ecl << pair { 0x6d0, 2000 }; // Set Health
            ecl << pair { 0x6f0, (int8_t)0x31 }; // Set Spell Ordinal
            break;
        case TH18_ST6_BOSS3:
            ECLStdExec(ecl, st6PostMaple, 2, 1);
            ECLJump(ecl, 0, 0x83dc, 60); // 0x8318, 0x835c, 0x83dc
            ECLJump(ecl, 0x5a94, 0x5ae4, 3);

            ecl.SetFile(2);
            ECLJump(ecl, 0x488, 0x504, 2); // Skip dialogue
            ecl << pair { 0xc64, (int8_t)0x32 }; // Change Nonspell
            ecl << pair { 0x1db0, (int16_t)30 }; // Disable Invincible
            ecl << pair { 0x1e70, (int16_t)0 } << pair { 0x1ec8, (int16_t)0 } << pair { 0x2008, (int16_t)0 }; // Disable Item Drops & SE
            ecl << pair { 0x216c, (int16_t)0 };
            break;
        case TH18_ST6_BOSS4:
            ECLStdExec(ecl, st6PostMaple, 2, 1);
            ECLJump(ecl, 0, 0x83dc, 60); // 0x8318, 0x835c, 0x83dc
            ECLJump(ecl, 0x5a94, 0x5ae4, 3);

            ecl.SetFile(2);
            ECLJump(ecl, 0x488, 0x504, 2); // Skip dialogue
            ECLJump(ecl, 0x5d8, 0x6c0, 2); // Utilize Spell Practice Jump
            ecl << pair { 0x6d0, 4500 }; // Set Health
            ecl << pair { 0x6f0, (int8_t)0x32 }; // Set Spell Ordinal
            break;
        case TH18_ST6_BOSS5:
            ECLStdExec(ecl, st6PostMaple, 3, 1);
            ECLJump(ecl, 0, 0x83dc, 60); // 0x8318, 0x835c, 0x83dc
            ECLJump(ecl, 0x5a94, 0x5ae4, 3);

            ecl.SetFile(2);
            ecl << pair { 0x25e8, (int16_t)0 };
            ECLJump(ecl, 0x488, 0x504, 2); // Skip dialogue
            ecl << pair { 0xc64, (int8_t)0x33 }; // Change Nonspell
            ecl << pair { 0x2528, (int16_t)30 }; // Disable Invincible
            ecl << pair { 0x261c, (int16_t)0 } << pair { 0x2760, (int16_t)0 }; // Disable Item Drops & SE
            ecl << pair { 0x28c4, (int16_t)0 };
            ecl << pair { 0x370, 176.0f };
            break;
        case TH18_ST6_BOSS6:
            ECLStdExec(ecl, st6PostMaple, 3, 1);
            ECLJump(ecl, 0, 0x83dc, 60); // 0x8318, 0x835c, 0x83dc
            ECLJump(ecl, 0x5a94, 0x5ae4, 3);

            ecl.SetFile(2);
            ECLJump(ecl, 0x488, 0x504, 2); // Skip dialogue
            ECLJump(ecl, 0x5d8, 0x6c0, 2); // Utilize Spell Practice Jump
            ecl << pair { 0x6d0, 3000 }; // Set Health
            ecl << pair { 0x6f0, (int8_t)0x33 }; // Set Spell Ordinal
            break;
        case TH18_ST6_BOSS7:
            ECLStdExec(ecl, st6PostMaple, 4, 1);
            ECLJump(ecl, 0, 0x83dc, 60); // 0x8318, 0x835c, 0x83dc
            ECLJump(ecl, 0x5a94, 0x5ae4, 3);

            ecl.SetFile(2);
            ecl << pair { 0x2d70, (int16_t)0 };
            ECLJump(ecl, 0x488, 0x504, 2); // Skip dialogue
            ecl << pair { 0xc64, (int8_t)0x34 }; // Change Nonspell
            ecl << pair { 0x2cb0, (int16_t)30 }; // Disable Invincible
            ecl << pair { 0x2da4, (int16_t)0 } << pair { 0x2ee8, (int16_t)0 }; // Disable Item Drops & SE
            ecl << pair { 0x304c, (int16_t)0 };
            break;
        case TH18_ST6_BOSS8:
            ECLStdExec(ecl, st6PostMaple, 4, 1);
            ECLJump(ecl, 0, 0x83dc, 60); // 0x8318, 0x835c, 0x83dc
            ECLJump(ecl, 0x5a94, 0x5ae4, 3);

            ecl.SetFile(2);
            ECLJump(ecl, 0x488, 0x504, 2); // Skip dialogue
            ECLJump(ecl, 0x5d8, 0x6c0, 2); // Utilize Spell Practice Jump
            ecl << pair { 0x6d0, 2700 }; // Set Health
            ecl << pair { 0x6f0, (int8_t)0x34 }; // Set Spell Ordinal
            break;
        case TH18_ST6_BOSS9:
            ECLStdExec(ecl, st6PostMaple, 5, 1);
            ECLJump(ecl, 0, 0x83dc, 60); // 0x8318, 0x835c, 0x83dc
            ECLJump(ecl, 0x5a94, 0x5ae4, 3);

            ecl.SetFile(2);
            ECLJump(ecl, 0x488, 0x504, 2); // Skip dialogue
            ECLJump(ecl, 0x5d8, 0x6c0, 2); // Utilize Spell Practice Jump
            ecl << pair { 0x6d0, 3500 }; // Set Health
            ecl << pair { 0x6f0, (int8_t)0x35 }; // Set Spell Ordinal
            break;
        case TH18_ST6_BOSS10:
            ECLStdExec(ecl, st6PostMaple, 5, 1);
            ECLJump(ecl, 0, 0x83dc, 60); // 0x8318, 0x835c, 0x83dc
            ECLJump(ecl, 0x5a94, 0x5ae4, 3);

            ecl.SetFile(2);
            ECLJump(ecl, 0x488, 0x504, 2); // Skip dialogue
            ECLJump(ecl, 0x5d8, 0x6c0, 2); // Utilize Spell Practice Jump
            ecl << pair { 0x6d0, 7000 }; // Set Health
            ecl << pair { 0x6f0, (int8_t)0x36 }; // Set Spell Ordinal

            switch (thPracParam.phase) {
            case 1:
                ecl << pair { 0x6d0, 5000 };
                ECLJump(ecl, 0x99c4, 0x9b64, 120, 122);
                break;
            case 2:
                ecl << pair { 0x6d0, 3500 };
                ECLJump(ecl, 0x99c4, 0x9d40, 120, 122);
                break;
            case 3:
                ecl << pair { 0x6d0, 1700 };
                ECLJump(ecl, 0x99c4, 0x9d40, 120, 122);
                ECLJump(ecl, 0x9dd0, 0x9ffc, 120, 0);
                break;
            default:
                break;
            }
            break;

        case TH18_ST7_MID1:
            ECLStdExec(ecl, st7PostMaple, 1, 1);
            if (thPracParam.dlg)
                ECLJump(ecl, 0, 0xaf78, 124); // 0xafa0, 0xafe4, 0xb064
            else
                ECLJump(ecl, 0, 0xafa0, 124); // 0xafa0, 0xafe4, 0xb064
            ecl.SetFile(3);
            ecl << pair { 0x2d0, 99999 } << pair { 0x2d8, (int16_t)0 } << pair { 0x368, 90 };
            ecl.SetPos(0x388);
            ecl << 0 << 0x00140017 << 0x01ff0000 << 0 << 90;
            ECLJump(ecl, 0, 0x428, 0);
            break;
        case TH18_ST7_MID2:
            ECLStdExec(ecl, st7PostMaple, 1, 1);
            ECLJump(ecl, 0, 0xafa0, 124); // 0xafa0, 0xafe4, 0xb064
            ecl.SetFile(3);
            ecl << pair { 0x2d0, 99999 } << pair { 0x2d8, (int16_t)0 } << pair { 0x368, 90 };
            ecl.SetPos(0x388);
            ecl << 0 << 0x00140017 << 0x01ff0000 << 0 << 90;
            ECLJump(ecl, 0, 0x4c4, 0);
            break;
        case TH18_ST7_MID3:
            ECLStdExec(ecl, st7PostMaple, 1, 1);
            ECLJump(ecl, 0, 0xafa0, 124); // 0xafa0, 0xafe4, 0xb064
            ecl.SetFile(3);
            ecl << pair { 0x2d0, 99999 } << pair { 0x2d8, (int16_t)0 } << pair { 0x368, 90 };
            ecl.SetPos(0x388);
            ecl << 0 << 0x00140017 << 0x01ff0000 << 0 << 90;
            ECLJump(ecl, 0, 0x560, 0);
            break;

        case TH18_ST7_END_NS1: {
            constexpr unsigned int st7DialogRead = 0xb050;

            ECLStdExec(ecl, st7PostMaple, 1, 1);

            if (thPracParam.dlg)
                ECLJump(ecl, 0, st7DialogRead, 124); // 0xafa0, 0xafe4, 0xb064

            else {
                ECLJump(ecl, 0, st7BossCreateCall, 124); // 0xafa0, 0xafe4, 0xb064
                ECLJump(ecl, st7EndPreDialogue, st7EndPostDialogue, 3);
                ecl.SetFile(2);
                ECLJump(ecl, st7bsPreDialogue, st7bsPostDialogue, 9); // Skip dialogue
            }
            break;
        }

        case TH18_ST7_END_S1: {
            constexpr unsigned int st7bsSpell1SPLifeSet = 0x8ac;

            ECLStdExec(ecl, st7PostMaple, 1, 1);
            ECLJump(ecl, 0, st7BossCreateCall, 124); // 0xafa0, 0xafe4, 0xb064
            ECLJump(ecl, st7EndPreDialogue, st7EndPostDialogue, 3);

            ecl.SetFile(2);
            ECLJump(ecl, st7bsPreDialogue, st7bsPostDialogue, 9); // Skip dialogue
            ECLJump(ecl, st7bsPrePushSpellID, st7bsSpell1SPLifeSet, 9); // Utilize Spell Practice Jump
            break;
        }

        case TH18_ST7_END_NS2: {
            constexpr unsigned int st7bsNon2BossItemCallOp = 0x1cb8 + 0x4;
            constexpr unsigned int st7bsNon2PlaySoundOp = 0x1de4 + 0x4;
            constexpr unsigned int st7bsSpell1Bounds = 0x60e0;
            constexpr unsigned int st7bsSpell1PostBounds = 0x6100;

            ECLStdExec(ecl, st7PostMaple, 1, 1);
            ECLJump(ecl, 0, st7BossCreateCall, 124); // 0xafa0, 0xafe4, 0xb064
            ECLJump(ecl, st7EndPreDialogue, st7EndPostDialogue, 3);

            ecl.SetFile(2);
            ECLJump(ecl, st7bsPreDialogue, st7bsSpell1Bounds, 2);      // Skip dialogue while setting
            ECLJump(ecl, st7bsSpell1PostBounds, st7bsPostDialogue, 9); // movement bounds from Spell1
            ecl << pair { st7bsNonSubCallOrd, (int8_t)0x32 }    // Change Nonspell (2)
                << pair { st7bsNon2BossItemCallOp, (int16_t)0 } // Disable item drops
                << pair { st7bsNon2PlaySoundOp, (int16_t)0 };   // Disable drop SFX
            break;
        }

        case TH18_ST7_END_S2: {
            constexpr unsigned int st7bsSpell2SPLifeSet = 0x948;

            ECLStdExec(ecl, st7PostMaple, 1, 1);
            ECLJump(ecl, 0, st7BossCreateCall, 124); // 0xafa0, 0xafe4, 0xb064
            ECLJump(ecl, st7EndPreDialogue, st7EndPostDialogue, 3);

            ecl.SetFile(2);
            ECLJump(ecl, st7bsPreDialogue, st7bsPostDialogue, 9); // Skip dialogue
            ECLJump(ecl, st7bsPrePushSpellID, st7bsSpell2SPLifeSet, 9); // Utilize Spell Practice Jump
            break;
        }

        case TH18_ST7_END_NS3: {
            constexpr unsigned int st7bsNon3InvulnVal = 0x23f4 + 0x10;
            constexpr unsigned int st7bsNon3BossItemCallOp = 0x24d8 + 0x4;
            constexpr unsigned int st7bsNon3PlaySoundOp = 0x2604 + 0x4;
            constexpr unsigned int st7bsNon3InterruptTimeVal = 0x2714 + 0x18;
            constexpr unsigned int st7bsNon3PreWait = 0x2770;
            constexpr unsigned int st7bsNon3PostWait = 0x27a4;

            ECLStdExec(ecl, st7PostMaple, 1, 1);
            ECLJump(ecl, 0, st7BossCreateCall, 124); // 0xafa0, 0xafe4, 0xb064
            ECLJump(ecl, st7EndPreDialogue, st7EndPostDialogue, 3);

            ecl.SetFile(2);
            ECLJump(ecl, st7bsPreDialogue, st7bsPostDialogue, 9); // Skip dialogue
            ecl << pair { st7bsNonSubCallOrd, (int8_t)0x33 }    // Change Nonspell (3)
                << pair { st7bsNon3InvulnVal, (int16_t)0 }      // Disable iframes
                << pair { st7bsNon3BossItemCallOp, (int16_t)0 } // Disable item drops
                << pair { st7bsNon3PlaySoundOp, (int16_t)0 }    // Disable drop SFX
                << pair { st7bsNon3InterruptTimeVal, (int16_t)(3600 - 120) }; // Reduce timer by wait time skipped
            ECLJump(ecl, st7bsNon3PreWait, st7bsNon3PostWait, 0); // Skip wait
            break;
        }

        case TH18_ST7_END_S3: {
            constexpr unsigned int st7bsSpell3SPLifeSet = 0x9e4;

            ECLStdExec(ecl, st7PostMaple, 1, 1);
            ECLJump(ecl, 0, st7BossCreateCall, 124); // 0xafa0, 0xafe4, 0xb064
            ECLJump(ecl, st7EndPreDialogue, st7EndPostDialogue, 3);

            ecl.SetFile(2);
            ECLJump(ecl, st7bsPreDialogue, st7bsPostDialogue, 9); // Skip dialogue
            ECLJump(ecl, st7bsPrePushSpellID, st7bsSpell3SPLifeSet, 9); // Utilize Spell Practice Jump
            break;
        }

        case TH18_ST7_END_NS4: {
            constexpr unsigned int st7bsNon4InvulnVal = 0x2c7c + 0x10;
            constexpr unsigned int st7bsNon4BossItemCallOp = 0x2d60 + 0x4;
            constexpr unsigned int st7bsNon4PlaySoundOp = 0x2e8c + 0x4;
            constexpr unsigned int st7bsNon4InterruptTimeVal = 0x2f9c + 0x18;
            constexpr unsigned int st7bsNon4PreWait = 0x2ff8;
            constexpr unsigned int st7bsNon4PostWait = 0x303c;

            ECLStdExec(ecl, st7PostMaple, 1, 1);
            ECLJump(ecl, 0, st7BossCreateCall, 124); // 0xafa0, 0xafe4, 0xb064
            ECLJump(ecl, st7EndPreDialogue, st7EndPostDialogue, 3);

            ecl.SetFile(2);
            ECLJump(ecl, st7bsPreDialogue, st7bsPostDialogue, 9); // Skip dialogue
            ecl << pair { st7bsNonSubCallOrd, (int8_t)0x34 }    // Change Nonspell (4)
                << pair { st7bsNon4InvulnVal, (int16_t)0 }      // Disable iframes
                << pair { st7bsNon4BossItemCallOp, (int16_t)0 } // Disable item drops
                << pair { st7bsNon4PlaySoundOp, (int16_t)0 }    // Disable drop SFX
                << pair { st7bsNon4InterruptTimeVal, (int16_t)(3600 - 120) }; // Reduce timer by wait time skipped
            ECLJump(ecl, st7bsNon4PreWait, st7bsNon4PostWait, 0); // Skip wait
            break;
        }

        case TH18_ST7_END_S4: {
            constexpr unsigned int st7bsSpell4SPLifeSet = 0xa80;

            ECLStdExec(ecl, st7PostMaple, 1, 1);
            ECLJump(ecl, 0, st7BossCreateCall, 124); // 0xafa0, 0xafe4, 0xb064
            ECLJump(ecl, st7EndPreDialogue, st7EndPostDialogue, 3);

            ecl.SetFile(2);
            ECLJump(ecl, st7bsPreDialogue, st7bsPostDialogue, 9); // Skip dialogue
            ECLJump(ecl, st7bsPrePushSpellID, st7bsSpell4SPLifeSet, 9); // Utilize Spell Practice Jump
            break;
        }

        case TH18_ST7_END_NS5: {
            constexpr unsigned int st7bsNon5InvulnVal = 0x3514 + 0x10;
            constexpr unsigned int st7bsNon5BossItemCallOp = 0x35f8 + 0x4;
            constexpr unsigned int st7bsNon5PlaySoundOp = 0x3724 + 0x4;
            constexpr unsigned int st7bsNon5InterruptTimeVal = 0x3834 + 0x18;
            constexpr unsigned int st7bsNon5PreWait = 0x3890;
            constexpr unsigned int st7bsNon5PostWait = 0x38c4;

            ECLStdExec(ecl, st7PostMaple, 1, 1);
            ECLJump(ecl, 0, st7BossCreateCall, 124); // 0xafa0, 0xafe4, 0xb064
            ECLJump(ecl, st7EndPreDialogue, st7EndPostDialogue, 3);

            ecl.SetFile(2);
            ECLJump(ecl, st7bsPreDialogue, st7bsPostDialogue, 9); // Skip dialogue
            ecl << pair { st7BossSpawnY, 96.0f } // Adjust boss spawn Y
                << pair { st7bsNonSubCallOrd, (int8_t)0x35 }    // Change Nonspell (5)
                << pair { st7bsNon5InvulnVal, (int16_t)0 }      // Disable iframes
                << pair { st7bsNon5BossItemCallOp, (int16_t)0 } // Disable item drops
                << pair { st7bsNon5PlaySoundOp, (int16_t)0 }    // Disable drop SFX
                << pair { st7bsNon5InterruptTimeVal, (int16_t)(4200 - 120) }; // Reduce timer by wait time skipped
            ECLJump(ecl, st7bsNon5PreWait, st7bsNon5PostWait, 0); // Skip wait (120f)
            break;
        }

        case TH18_ST7_END_S5: {
            constexpr unsigned int st7bsNon5Bounds = 0x38c4;
            constexpr unsigned int st7bsNon5PostBounds = 0x38e4;
            constexpr unsigned int st7bsSpell5SPLifeSet = 0xb1c;

            ECLStdExec(ecl, st7PostMaple, 1, 1);
            ECLJump(ecl, 0, st7BossCreateCall, 124); // 0xafa0, 0xafe4, 0xb064
            ECLJump(ecl, st7EndPreDialogue, st7EndPostDialogue, 3);

            ecl.SetFile(2);
            ECLJump(ecl, st7bsPreDialogue, st7bsNon5Bounds, 2);      // Skip dialogue while setting
            ECLJump(ecl, st7bsNon5PostBounds, st7bsPostDialogue, 9); // movement bounds from Non5
            ECLJump(ecl, st7bsPrePushSpellID, st7bsSpell5SPLifeSet, 9); // Utilize Spell Practice Jump
            break;
        }

        case TH18_ST7_END_NS6: {
            constexpr unsigned int st7bsNon6InvulnVal = 0x3d9c + 0x10;
            constexpr unsigned int st7bsNon6BossItemCallOp = 0x3eb0 + 0x4;
            constexpr unsigned int st7bsNon6PlaySoundOp = 0x3fdc + 0x4;
            constexpr unsigned int st7bsNon6InterruptTimeVal = 0x40ec + 0x18;
            constexpr unsigned int st7bsNon6PreWait = 0x4158;
            constexpr unsigned int st7bsNon6PostWait = 0x418c;

            ECLStdExec(ecl, st7PostMaple, 1, 1);
            ECLJump(ecl, 0, st7BossCreateCall, 124); // 0xafa0, 0xafe4, 0xb064
            ECLJump(ecl, st7EndPreDialogue, st7EndPostDialogue, 3);

            ecl.SetFile(2);
            ECLJump(ecl, st7bsPreDialogue, st7bsPostDialogue, 9); // Skip dialogue
            ecl << pair { st7bsNonSubCallOrd, (int8_t)0x36 }    // Change Nonspell (6)
                << pair { st7bsNon6InvulnVal, (int16_t)0 }      // Disable iframes
                << pair { st7bsNon6BossItemCallOp, (int16_t)0 } // Disable item drops
                << pair { st7bsNon6PlaySoundOp, (int16_t)0 }    // Disable drop SFX
                << pair { st7bsNon6InterruptTimeVal, (int16_t)(4200 - 120) }; // Reduce timer by wait time skipped
            ECLJump(ecl, st7bsNon6PreWait, st7bsNon6PostWait, 0); // Skip wait (120f)
            break;
        }

        case TH18_ST7_END_S6: {
            constexpr unsigned int st7bsSpell6SPLifeSet = 0xbb8;
            constexpr unsigned int st7bsSpell6FloatInterpTime = 0xc678 + 0x18;
            constexpr unsigned int st7bsSpell6FloatInterpInit = 0xc678 + 0x20;

            ECLStdExec(ecl, st7PostMaple, 1, 1);
            ECLJump(ecl, 0, st7BossCreateCall, 124); // 0xafa0, 0xafe4, 0xb064
            ECLJump(ecl, st7EndPreDialogue, st7EndPostDialogue, 3);

            ecl.SetFile(2);
            ECLJump(ecl, st7bsPreDialogue, st7bsPostDialogue, 9); // Skip dialogue
            ECLJump(ecl, st7bsPrePushSpellID, st7bsSpell6SPLifeSet, 9); // Utilize Spell Practice Jump

            switch (thPracParam.phase) {
            case 1:
                ecl << pair { st7bsSpell6FloatInterpTime, 1 }
                    << pair { st7bsSpell6FloatInterpInit, 60.0f }; // Already start at min. delay
                break;
            default:
                break;
            }
            break;
        }

        case TH18_ST7_END_NS7: {
            constexpr unsigned int st7bsNon7InvulnVal = 0x4664 + 0x10;
            constexpr unsigned int st7bsNon7BossItemCallOp = 0x4748 + 0x4;
            constexpr unsigned int st7bsNon7PlaySoundOp = 0x4874 + 0x4;
            constexpr unsigned int st7bsNon7InterruptTimeVal = 0x4984 + 0x18;
            constexpr unsigned int st7bsNon7PreWait = 0x49e0;
            constexpr unsigned int st7bsNon7PostWait = 0x4a24;

            ECLStdExec(ecl, st7PostMaple, 1, 1);
            ECLJump(ecl, 0, st7BossCreateCall, 124); // 0xafa0, 0xafe4, 0xb064
            ECLJump(ecl, st7EndPreDialogue, st7EndPostDialogue, 3);

            ecl.SetFile(2);
            ECLJump(ecl, st7bsPreDialogue, st7bsPostDialogue, 9); // Skip dialogue
            ecl << pair { st7bsNonSubCallOrd, (int8_t)0x37 }    // Change Nonspell (7)
                << pair { st7bsNon7InvulnVal, (int16_t)0 }      // Disable iframes
                << pair { st7bsNon7BossItemCallOp, (int16_t)0 } // Disable item drops
                << pair { st7bsNon7PlaySoundOp, (int16_t)0 }    // Disable drop SFX
                << pair { st7bsNon7InterruptTimeVal, (int16_t)(4200 - 120) }; // Reduce timer by wait time skipped
            ECLJump(ecl, st7bsNon7PreWait, st7bsNon7PostWait, 0); // Skip wait (120f)
            break;
        }

        case TH18_ST7_END_S7: {
            constexpr unsigned int st7bsSpell7SPLifeSet = 0xc54;

            ECLStdExec(ecl, st7PostMaple, 1, 1);
            ECLJump(ecl, 0, st7BossCreateCall, 124); // 0xafa0, 0xafe4, 0xb064
            ECLJump(ecl, st7EndPreDialogue, st7EndPostDialogue, 3);

            ecl.SetFile(2);
            ECLJump(ecl, st7bsPreDialogue, st7bsPostDialogue, 9); // Skip dialogue
            ECLJump(ecl, st7bsPrePushSpellID, st7bsSpell7SPLifeSet, 9); // Utilize Spell Practice Jump
            break;
        }

        case TH18_ST7_END_NS8: {
            constexpr unsigned int st7bsNon8InvulnVal = 0x4efc + 0x10;
            constexpr unsigned int st7bsNon8BossItemCallOp = 0x4fe0 + 0x4;
            constexpr unsigned int st7bsNon8PlaySoundOp = 0x510c + 0x4;
            constexpr unsigned int st7bsNon8InterruptTimeVal = 0x521c + 0x18;
            constexpr unsigned int st7bsNon8PreWait = 0x5278;
            constexpr unsigned int st7bsNon8PostWait = 0x52bc;

            ECLStdExec(ecl, st7PostMaple, 1, 1);
            ECLJump(ecl, 0, st7BossCreateCall, 124); // 0xafa0, 0xafe4, 0xb064
            ECLJump(ecl, st7EndPreDialogue, st7EndPostDialogue, 3);

            ecl.SetFile(2);
            ECLJump(ecl, st7bsPreDialogue, st7bsPostDialogue, 9); // Skip dialogue
            ecl << pair { st7bsNonSubCallOrd, (int8_t)0x38 }    // Change Nonspell (8)
                << pair { st7bsNon8InvulnVal, (int16_t)0 }      // Disable iframes
                << pair { st7bsNon8BossItemCallOp, (int16_t)0 } // Disable item drops
                << pair { st7bsNon8PlaySoundOp, (int16_t)0 }    // Disable drop SFX
                << pair { st7bsNon8InterruptTimeVal, (int16_t)(4200 - 120) }; // Reduce timer by wait time skipped
            ECLJump(ecl, st7bsNon8PreWait, st7bsNon8PostWait, 0); // Skip wait
            break;
        }

        case TH18_ST7_END_S8: {
            constexpr unsigned int st7bsSpell8SPLifeSet = 0xcf0;

            ECLStdExec(ecl, st7PostMaple, 1, 1);
            ECLJump(ecl, 0, st7BossCreateCall, 124); // 0xafa0, 0xafe4, 0xb064
            ECLJump(ecl, st7EndPreDialogue, st7EndPostDialogue, 3);

            ecl.SetFile(2);
            ECLJump(ecl, st7bsPreDialogue, st7bsPostDialogue, 9); // Skip dialogue
            ECLJump(ecl, st7bsPrePushSpellID, st7bsSpell8SPLifeSet, 9); // Utilize Spell Practice Jump
            break;
        }

        case TH18_ST7_END_S9: {
            constexpr unsigned int st7bsSpell9SPLifeSet = 0xd8c;

            ECLStdExec(ecl, st7PostMaple, 1, 1);
            ECLJump(ecl, 0, st7BossCreateCall, 124); // 0xafa0, 0xafe4, 0xb064
            ECLJump(ecl, st7EndPreDialogue, st7EndPostDialogue, 3);

            ecl.SetFile(2);
            ECLJump(ecl, st7bsPreDialogue, st7bsPostDialogue, 9); // Skip dialogue
            ECLJump(ecl, st7bsPrePushSpellID, st7bsSpell9SPLifeSet, 9); // Utilize Spell Practice Jump
            break;
        }

        case TH18_ST7_END_S10: {
            constexpr unsigned int st7bsHurtbox = 0x76c;
            constexpr unsigned int st7bsPostHurtbox = 0x784;
            constexpr unsigned int st7bsSpell8Hurtbox = 0xf908;
            constexpr unsigned int st7bsSpell8PostHurtbox = 0xf934;
            constexpr unsigned int st7bsSpell10SPLifeSet = 0xe28;

            ECLStdExec(ecl, st7PostMaple, 1, 1);
            ECLJump(ecl, 0, st7BossCreateCall, 124); // 0xafa0, 0xafe4, 0xb064
            ECLJump(ecl, st7EndPreDialogue, st7EndPostDialogue, 3);

            ecl.SetFile(2);
            ECLJump(ecl, st7bsPreDialogue, st7bsSpell8Hurtbox, 2); // Skip dialogue
            ECLJump(ecl, st7bsSpell8PostHurtbox, st7bsPostDialogue, 9); // and grab the Dragon Eater hurtbox
            ECLJump(ecl, st7bsHurtbox, st7bsPostHurtbox, 9); // Avoid overwriting hurtbox (while still setting chapter 43 just in case)
            ECLJump(ecl, st7bsPrePushSpellID, st7bsSpell10SPLifeSet, 9); // Utilize Spell Practice Jump

            switch (thPracParam.phase) {
            case 1:
                ecl << pair { st7bsSpell10SPLifeSet + 0x10, 9000 };
                ECLJump(ecl, 0x68f4, 0x69a0, 90);
                break;
            case 2:
                ecl << pair { st7bsSpell10SPLifeSet + 0x10, 6500 };
                ECLJump(ecl, 0x68f4, 0x6a4c, 90);
                break;
            case 3:
                ecl << pair { st7bsSpell10SPLifeSet + 0x10, 4000 };
                ECLJump(ecl, 0x68cc, 0x6b40, 90);
                break;
            case 4:
                ECLJump(ecl, 0x68cc, 0x6b40, 90);
                ECLJump(ecl, 0x6b6c, 0x6c18, 90);
                break;
            default:
                break;
            }
            break;
        }
        default:
            break;
        }
    }

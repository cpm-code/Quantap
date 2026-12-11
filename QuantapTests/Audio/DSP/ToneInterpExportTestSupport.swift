import CoreGraphics
@testable import Quantap
import Testing

enum ToneInterpExport {
    struct Row {
        let kind: String
        let nodes: [DSPToneGraphicNode]
        let hz: Double
        let bits: UInt64
    }

    struct KernelBin {
        let k: Int
        let hz: Double
        let bits: UInt64
    }

    static func node(_ hz: Double, _ db: Double) -> DSPToneGraphicNode {
        DSPToneGraphicNode(hz: hz, db: db)
    }

    static let duplicate = [
        node(40, 0),
        node(480, 1),
        node(1_500, 2),
        node(1_500, 9),
        node(8_400, -4),
    ]

    static let unsorted = [
        node(90, -2),
        node(4_800, 5),
        node(240, 1),
        node(8_400, 0.5),
    ]

    /// 0.3 Hz and 0.7 Hz sit under the 1 Hz log floor. 480 Hz is the next anchor.
    static let under1Hz = [
        node(0.3, 1.25),
        node(0.7, -2.5),
        node(480, 4),
    ]

    static let nonFinite = [
        node(90, -3),
        node(8_400, 6),
    ]

    static let one = [node(1_000, 3)]

    /// Kernel bins `k · 96_000 / 2048` on the frozen 64-point polyline.
    static let kernelBins = [
        KernelBin(k: 0, hz: 0, bits: 0x0000_0000_0000_0000),
        KernelBin(k: 1, hz: 46.875, bits: 0x3FEE_37B8_7303_F37C),
        KernelBin(k: 17, hz: 796.875, bits: 0x3FE0_3074_F1BE_D722),
        KernelBin(k: 512, hz: 24_000, bits: 0x3FC5_6BE9_5DCC_C40D),
        KernelBin(k: 1_024, hz: StreamFormat.dvdRate, bits: 0x3FC5_6BE9_5DCC_C40D),
    ]

    /// `20 · 2^(i / 6.4)` and `sin(i)` for i = 0..<64, stored as IEEE bits.
    static let kernelNodes: [DSPToneGraphicNode] = kernelPairs.map { pair in
        DSPToneGraphicNode(hz: Double(bitPattern: pair.0), db: Double(bitPattern: pair.1))
    }

    static let rows: [Row] = fixedRows + kernelBins.map { bin in
        Row(kind: "kernelGrid", nodes: kernelNodes, hz: bin.hz, bits: bin.bits)
    }

    private static let fixedRows: [Row] = [
        Row(kind: "empty", nodes: [], hz: 1_000, bits: 0x0000_0000_0000_0000),
        Row(kind: "empty", nodes: [], hz: .nan, bits: 0x0000_0000_0000_0000),
        Row(kind: "empty", nodes: [], hz: .infinity, bits: 0x0000_0000_0000_0000),
        Row(kind: "empty", nodes: [], hz: -.infinity, bits: 0x0000_0000_0000_0000),
        Row(kind: "one", nodes: one, hz: 10, bits: 0x4008_0000_0000_0000),
        Row(kind: "one", nodes: one, hz: 1_000, bits: 0x4008_0000_0000_0000),
        Row(kind: "one", nodes: one, hz: 1_000_000, bits: 0x4008_0000_0000_0000),
        Row(kind: "one", nodes: one, hz: .nan, bits: 0x4008_0000_0000_0000),
        Row(kind: "one", nodes: one, hz: .infinity, bits: 0x4008_0000_0000_0000),
        Row(kind: "one", nodes: one, hz: -.infinity, bits: 0x4008_0000_0000_0000),
        Row(kind: "one", nodes: one, hz: 0, bits: 0x4008_0000_0000_0000),
        Row(kind: "one", nodes: one, hz: -1, bits: 0x4008_0000_0000_0000),
        Row(kind: "duplicate", nodes: duplicate, hz: 40, bits: 0x0000_0000_0000_0000),
        Row(kind: "duplicate", nodes: duplicate, hz: 480, bits: 0x3FF0_0000_0000_0000),
        Row(kind: "duplicate", nodes: duplicate, hz: 1_500, bits: 0x4000_0000_0000_0000),
        Row(kind: "duplicate", nodes: duplicate, hz: 2_000, bits: 0x401B_510C_D6B0_87D5),
        Row(kind: "duplicate", nodes: duplicate, hz: 4_800, bits: 0x3FCC_86BC_375C_D400),
        Row(kind: "duplicate", nodes: duplicate, hz: 8_400, bits: 0xC010_0000_0000_0000),
        Row(kind: "duplicate", nodes: duplicate, hz: 20_000, bits: 0xC010_0000_0000_0000),
        Row(kind: "unsorted", nodes: unsorted, hz: 50, bits: 0xC000_0000_0000_0000),
        Row(kind: "unsorted", nodes: unsorted, hz: 200, bits: 0xBFE3_051E_F153_FDBA),
        Row(kind: "unsorted", nodes: unsorted, hz: 2_000, bits: 0x400B_ABD3_795D_4B2A),
        Row(kind: "unsorted", nodes: unsorted, hz: 6_000, bits: 0x3FE1_83A3_7DCC_86CC),
        Row(kind: "unsorted", nodes: unsorted, hz: 8_400, bits: 0x3FE0_0000_0000_0000),
        Row(kind: "unsorted", nodes: unsorted, hz: 9_000, bits: 0x3FE0_0000_0000_0000),
        Row(kind: "under1Hz", nodes: under1Hz, hz: 0.1, bits: 0x3FF4_0000_0000_0000),
        Row(kind: "under1Hz", nodes: under1Hz, hz: 0.5, bits: 0x3FF4_0000_0000_0000),
        Row(kind: "under1Hz", nodes: under1Hz, hz: 0.7, bits: 0x3FF4_0000_0000_0000),
        Row(kind: "under1Hz", nodes: under1Hz, hz: 1, bits: 0xC004_0000_0000_0000),
        Row(kind: "under1Hz", nodes: under1Hz, hz: 90, bits: 0x4001_E68C_B73D_A292),
        Row(kind: "under1Hz", nodes: under1Hz, hz: 480, bits: 0x4010_0000_0000_0000),
        Row(kind: "nonFinite", nodes: nonFinite, hz: .nan, bits: 0x4018_0000_0000_0000),
        Row(kind: "nonFinite", nodes: nonFinite, hz: .infinity, bits: 0x4018_0000_0000_0000),
        Row(kind: "nonFinite", nodes: nonFinite, hz: -.infinity, bits: 0xC008_0000_0000_0000),
        Row(kind: "nonFinite", nodes: nonFinite, hz: 0, bits: 0xC008_0000_0000_0000),
        Row(kind: "nonFinite", nodes: nonFinite, hz: 90, bits: 0xC008_0000_0000_0000),
        Row(kind: "nonFinite", nodes: nonFinite, hz: 1_500, bits: 0x4004_A7D3_4322_96DA),
        Row(kind: "nonFinite", nodes: nonFinite, hz: 8_400, bits: 0x4018_0000_0000_0000),
    ]

    private static let kernelPairs: [(UInt64, UInt64)] = [
        (0x4034_0000_0000_0000, 0x0000_0000_0000_0000),
        (0x4036_49A8_FDC2_E814, 0x3FEA_ED54_8F09_0CEE),
        (0x4038_D64F_DF16_C12A, 0x3FED_18F6_EAD1_B446),
        (0x403B_AD9E_5C48_EAE6, 0x3FC2_1038_6DB6_D55B),
        (0x403E_D81E_92B5_4912, 0xBFE8_37B9_DDDC_1EAE),
        (0x4041_2FAA_57DD_1AEC, 0xBFEE_AF81_F5E0_9933),
        (0x4043_26ED_C5A6_DA88, 0xBFD1_E1F1_8AB0_A2C0),
        (0x4045_57C2_4416_F225, 0x3FE5_0608_C26D_0A08),
        (0x4047_C8BD_8CBE_24DA, 0x3FEF_A8D2_A028_CF7B),
        (0x404A_8136_2C44_A362, 0x3FDA_6026_360C_2F91),
        (0x404D_8959_90E5_C1E9, 0xBFE1_689E_F5F3_4F52),
        (0x4050_7522_4F66_D75A, 0xBFEF_FFEB_762E_93EB),
        (0x4052_570F_8A1D_46D4, 0xBFE1_2B9A_F7D7_65A5),
        (0x4054_701D_07DA_E6D1, 0x3FDA_E404_4881_C506),
        (0x4056_C699_0A12_BAC6, 0x3FEF_B30E_327C_5E45),
        (0x4059_618A_7879_EB78, 0x3FE4_CF28_71CE_C2E8),
        (0x405C_48C6_001F_0AC0, 0xBFD2_6D02_085F_20F8),
        (0x405F_8505_9D01_375E, 0xBFEE_C3C4_AC42_882B),
        (0x4061_9001_6A73_53A2, 0xBFE8_0816_6813_1E26),
        (0x4063_9249_F924_EB48, 0x3FC3_2F2D_28F5_84CF),
        (0x4065_CF66_4B9C_A5DA, 0x3FED_36D8_F55D_3CE0),
        (0x4068_4E11_0509_543E, 0x3FEA_C5E2_0BB0_D7ED),
        (0x406B_15C9_D49A_6933, 0xBF82_20A2_9F6E_B9F4),
        (0x406E_2EEB_FFA0_0198, 0xBFEB_143C_D024_7D02),
        (0x4070_D163_BFD8_C44C, 0xBFEC_FA7F_7919_140F),
        (0x4072_BDDE_802D_411B, 0xBFC0_F0E6_F31E_809D),
        (0x4074_E2AE_8837_EB53, 0x3FE8_66E0_FAC3_2583),
        (0x4077_4645_7267_D699, 0x3FEE_9AA1_B0E5_BA30),
        (0x4079_EFD1_8A83_B4B1, 0x3FD1_5685_3B45_14D6),
        (0x407C_E753_6327_7751, 0xBFE5_3C7D_20A6_C9E7),
        (0x4080_1ADA_F1A6_765A, 0xBFEF_9DF4_7F1C_903D),
        (0x4081_F274_8A15_BA42, 0xBFD9_DBC0_B640_FC81),
        (0x4084_0000_0000_0000, 0x3FE1_A549_9142_6566),
        (0x4086_49A8_FDC2_E814, 0x3FEF_FF47_2841_6238),
        (0x4088_D64F_DF16_C12A, 0x3FE0_EE3E_D038_7DA1),
        (0x408B_AD9E_5C48_EAE6, 0xBFDB_6758_488C_CBE8),
        (0x408E_D81E_92B5_4912, 0xBFEF_BCA7_018C_E1C4),
        (0x4091_2FAA_57DD_1AEC, 0xBFE4_97DD_488F_E90F),
        (0x4093_26ED_C5A6_DA88, 0x3FD2_F7B3_EA47_9A9D),
        (0x4095_57C2_4416_F225, 0x3FEE_D769_6C04_06EA),
        (0x4097_C8BD_8CBE_24DA, 0x3FE7_D7F7_8E02_7F00),
        (0x409A_8136_2C44_A362, 0xBFC4_4DBF_6375_D1C8),
        (0x409D_8959_90E5_C1E9, 0xBFED_5424_FF4C_0FED),
        (0x40A0_7522_4F66_D75A, 0xBFEA_9DE6_10A7_5113),
        (0x40A2_570F_8A1D_46D4, 0x3F92_2074_159D_B041),
        (0x40A4_701D_07DA_E6D1, 0x3FEB_3A9A_073D_9B03),
        (0x40A6_C699_0A12_BAC6, 0x3FEC_DB73_3CA2_18B1),
        (0x40A9_618A_7879_EB78, 0x3FBF_A27C_F8DA_F6F6),
        (0x40AC_48C6_001F_0AC0, 0xBFE8_958A_CCAC_4F81),
        (0x40AF_8505_9D01_375E, 0xBFEE_8524_4882_67D7),
        (0x40B1_9001_6A73_53A2, 0xBFD0_CABF_E5FC_DFC8),
        (0x40B3_9249_F924_EB48, 0x3FE5_7284_74E2_5082),
        (0x40B5_CF66_4B9C_A5DA, 0x3FEF_9274_0724_A4C7),
        (0x40B8_4E11_0509_543E, 0x3FD9_56D6_70EC_78B0),
        (0x40BB_15C9_D49A_6933, 0xBFE1_E199_9245_C7CA),
        (0x40BE_2EEB_FFA0_0198, 0xBFEF_FDFE_8FB2_A06C),
        (0x40C0_D163_BFD8_C44C, 0xBFE0_B08B_BA25_191A),
        (0x40C2_BDDE_802D_411B, 0x3FDB_EA1F_93DD_43A0),
        (0x40C4_E2AE_8837_EB53, 0x3FEF_C59C_DC13_B64E),
        (0x40C7_4645_7267_D699, 0x3FE4_6028_6299_0CCB),
        (0x40C9_EFD1_8A83_B4B1, 0xBFD3_8204_6846_E0C2),
        (0x40CC_E753_6327_7751, 0xBFEE_EA6F_D048_A7EA),
        (0x40D0_1ADA_F1A6_765A, 0xBFE7_A75E_46BE_2C4F),
        (0x40D1_F274_8A15_BA42, 0x3FC5_6BE9_5DCC_C40D),
    ]
}

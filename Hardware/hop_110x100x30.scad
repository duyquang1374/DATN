// =====================================================================
//  HỘP CHỮ NHẬT CÓ NẮP ĐẬY ĐỊNH VỊ (11cm x 10cm x 3cm LỌT LÒNG)
//  - Kích thước lọt lòng: Dài 110mm x Rộng 100mm x Cao 30mm
//  - Độ dày thành / đáy / mặt nắp: 2mm
//  - Kích thước phủ bì (khi đậy nắp): 114mm x 104mm x 34mm
//  - Kiểu nắp: Nắp phẳng cùng kích thước phủ bì, có gờ âm định vị
//    cao 3mm vát mép dẫn hướng, khe hở lắp ghép 0.25mm mỗi bên
//  Phần mềm: OpenSCAD
// =====================================================================

// Chế độ hiển thị / xuất file:
//   "print_both" : Đặt thân và nắp cạnh nhau để in 3D cùng lúc
//   "box"        : Chỉ thân hộp (để xuất STL thân)
//   "lid"        : Chỉ nắp hộp - đặt ngửa để in không cần support
//   "assembled"  : Lắp ráp hoàn chỉnh (nắp đậy lên thân để kiểm tra)
PART = "print_both";

// --- THÔNG SỐ KÍCH THƯỚC (đơn vị: mm) ---
INNER_L = 110;      // Chiều dài lọt lòng (11 cm)
INNER_W = 100;      // Chiều rộng lọt lòng (10 cm)
INNER_H = 30;       // Chiều cao lọt lòng (3 cm)

WALL    = 2.0;      // Độ dày thành hộp
BOTTOM  = 2.0;      // Độ dày đáy hộp
LID_TOP = 2.0;      // Độ dày mặt nắp

OUTER_R = 2.0;      // Bán kính bo góc ngoài (bằng độ dày thành để thành đều 2mm)

// --- THÔNG SỐ GỜ ĐỊNH VỊ NẮP ---
CLEARANCE   = 0.25; // Khe hở mỗi bên giữa gờ nắp và thành trong hộp (vừa khít, dễ mở)
LIP_H       = 3.0;  // Chiều cao gờ định vị cắm vào miệng hộp
LIP_WALL    = 2.0;  // Độ dày thành gờ định vị
LIP_OUTER_R = 1.0;  // Bo nhẹ 4 góc ngoài của gờ để tránh cấn góc khi in 3D
LIP_CHAMFER = 0.6;  // Vát mép đầu gờ 45 độ giúp đậy nắp dễ dàng

// Độ mịn đường cong bo tròn
$fn = 64;

// --- KÍCH THƯỚC PHỦ BÌ TÍNH TOÁN ---
OUTER_L = INNER_L + 2 * WALL;
OUTER_W = INNER_W + 2 * WALL;
BOX_H   = BOTTOM + INNER_H;

// Hàm tạo hình chữ nhật 2D bo góc tâm tại gốc tọa độ
module rounded_rect_2d(len, wid, r) {
    if (r <= 0) {
        square([len, wid], center = true);
    } else {
        offset(r = r)
            square([len - 2 * r, wid - 2 * r], center = true);
    }
}

// Module thân hộp (đáy nằm tại Z = 0)
module box_body() {
    color([0.25, 0.55, 0.85])
    difference() {
        // Khối vỏ ngoài bo góc
        linear_extrude(height = BOX_H)
            rounded_rect_2d(OUTER_L, OUTER_W, OUTER_R);

        // Khoang rỗng lọt lòng đúng 110 x 100 x 30 mm
        translate([0, 0, BOTTOM])
            linear_extrude(height = INNER_H + 1)
                square([INNER_L, INNER_W], center = true);
    }
}

// Module nắp hộp (mặt ngoài nắp nằm tại Z = 0, gờ hướng lên +Z để in không cần support)
module box_lid() {
    lip_l = INNER_L - 2 * CLEARANCE;
    lip_w = INNER_W - 2 * CLEARANCE;
    lip_inner_l = lip_l - 2 * LIP_WALL;
    lip_inner_w = lip_w - 2 * LIP_WALL;
    straight_h = max(0.2, LIP_H - LIP_CHAMFER);

    color([0.35, 0.75, 0.55])
    union() {
        // 1. Mặt nắp phẳng bo góc khớp với thân hộp
        linear_extrude(height = LID_TOP)
            rounded_rect_2d(OUTER_L, OUTER_W, OUTER_R);

        // 2. Gờ định vị có vát mép dẫn hướng ở đầu
        difference() {
            union() {
                // Phần thân gờ thẳng
                translate([0, 0, LID_TOP])
                    linear_extrude(height = straight_h)
                        rounded_rect_2d(lip_l, lip_w, LIP_OUTER_R);

                // Phần đầu gờ vát mép 45 độ
                hull() {
                    translate([0, 0, LID_TOP + straight_h - 0.01])
                        linear_extrude(height = 0.01)
                            rounded_rect_2d(lip_l, lip_w, LIP_OUTER_R);

                    translate([0, 0, LID_TOP + LIP_H - 0.01])
                        linear_extrude(height = 0.01)
                            rounded_rect_2d(
                                lip_l - 2 * LIP_CHAMFER,
                                lip_w - 2 * LIP_CHAMFER,
                                max(0.2, LIP_OUTER_R - LIP_CHAMFER)
                            );
                }
            }

            // Khoét rỗng lòng gờ định vị
            translate([0, 0, LID_TOP - 0.5])
                linear_extrude(height = LIP_H + 1)
                    rounded_rect_2d(lip_inner_l, lip_inner_w, 0.5);
        }
    }
}

// --- HIỂN THỊ THEO CHẾ ĐỘ CHỌN ---
if (PART == "box") {
    box_body();
} else if (PART == "lid") {
    box_lid();
} else if (PART == "assembled") {
    box_body();
    translate([0, 0, BOX_H + LID_TOP])
        rotate([180, 0, 0])
            box_lid();
} else {
    // "print_both": đặt cạnh nhau theo trục Y, cách nhau 10mm
    translate([0, -(OUTER_W / 2 + 5), 0])
        box_body();
    translate([0, +(OUTER_W / 2 + 5), 0])
        box_lid();
}


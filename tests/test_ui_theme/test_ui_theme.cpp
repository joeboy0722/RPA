/*
 * test_ui_theme.cpp — Design System Token、分類雜湊與 DPI 換算單元測試
 */

#include "../test_framework.h"
#include "rpa_theme_tokens.h"
#include "rpa_dpi_utils.h"

#include <cmath>

RPA_TEST_CASE(theme_color_conversions) {
    using namespace rpa::theme;
    RPA_EXPECT_EQ(kAccent.ToColorRef(), RGB(0x3D, 0x8B, 0xFD));
    D2D1_COLOR_F d = kBgApp.ToD2D();
    RPA_EXPECT_TRUE(std::fabs(d.r - (static_cast<float>(0x1B) / 255.0f)) < 1e-4f);
    RPA_EXPECT_TRUE(std::fabs(d.a - 1.0f) < 1e-4f);

    ColorRgba muted = kAccent.WithAlpha(0x38);
    RPA_EXPECT_EQ(muted.a, static_cast<uint8_t>(0x38));
    RPA_EXPECT_EQ(muted.r, kAccent.r);
}

RPA_TEST_CASE(data_type_and_category_colors) {
    using namespace rpa::theme;
    /* 型別色不可混同 */
    RPA_EXPECT_TRUE(ColorForDataType(RPA_TYPE_BOOL).ToColorRef() !=
                    ColorForDataType(RPA_TYPE_INT64).ToColorRef());
    RPA_EXPECT_TRUE(ColorForDataType(RPA_TYPE_IMAGE).ToColorRef() !=
                    ColorForDataType(RPA_TYPE_STRING).ToColorRef());

    /* ControlFlow 與 Pure 固定色 */
    ColorRgba cf = ColorForNodeCategory(RPA_NODE_CONTROL_FLOW, "流程控制/分支");
    RPA_EXPECT_EQ(cf.ToColorRef(), RGB(0x9B, 0x87, 0xF5));

    ColorRgba pure = ColorForNodeCategory(RPA_NODE_PURE, "運算/比較");
    RPA_EXPECT_EQ(pure.ToColorRef(), RGB(0x5C, 0xA8, 0x94));

    /* 相同頂層分類應得到確定性一致的顏色 */
    ColorRgba a1 = ColorForNodeCategory(RPA_NODE_ACTION, "輸入操控/滑鼠");
    ColorRgba a2 = ColorForNodeCategory(RPA_NODE_ACTION, "輸入操控/鍵盤");
    RPA_EXPECT_EQ(a1.ToColorRef(), a2.ToColorRef());
}

RPA_TEST_CASE(dpi_scaling_roundtrip) {
    using namespace rpa::theme;
    RPA_EXPECT_EQ(ScaleDip(100, 96), 100);
    RPA_EXPECT_EQ(ScaleDip(100, 144), 150);
    RPA_EXPECT_EQ(ScaleDip(100, 192), 200);
    RPA_EXPECT_EQ(UnscaleDip(150, 144), 100);
    RPA_EXPECT_EQ(UnscaleDip(200, 192), 100);

    RPA_EXPECT_TRUE(std::fabs(ScaleDipF(24.0f, 144) - 36.0f) < 1e-3f);
    RPA_EXPECT_TRUE(std::fabs(UnscaleDipF(36.0f, 144) - 24.0f) < 1e-3f);
}

int main() {
    RPA_RUN_TEST(theme_color_conversions);
    RPA_RUN_TEST(data_type_and_category_colors);
    RPA_RUN_TEST(dpi_scaling_roundtrip);
    RPA_TEST_SUMMARY();
}

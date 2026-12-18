#include "ui/theme.h"

#include <QFontMetricsF>
#include <QGuiApplication>
#include <QTextLayout>
#include <QTextLine>
#include <QTextOption>

#include <algorithm>
#include <cmath>

namespace {

// colors as 0xAARRGGBB
constexpr QRgb BG_WINDOW = 0xffffffff;
constexpr QRgb BG_INPUT = 0xfff6f7f9;
constexpr QRgb BG_MENU = 0xffffffff;
constexpr QRgb BG_SELECTED = 0xffdce6f8;
constexpr QRgb BG_KEY = 0xfff6f7f9;
constexpr QRgb BG_PROBLEM = 0xfffbeeee;
constexpr QRgb BG_FULL_TEXT = 0xfff3f5f8; // a shade below the window and the input bar
constexpr QRgb FG = 0xff1f2329;
constexpr QRgb FG_FULL_TEXT = 0xff1f2329;
constexpr QRgb FG_FULL_TEXT_DIM = 0xff6b7280;
constexpr QRgb FG_DIM = 0xff6b7280;
constexpr QRgb FG_HEADER = 0xff4a5a78;
constexpr QRgb FG_PROBLEM = 0xff8a2a2a;
constexpr QRgb ACCENT = 0xff2f62d0;
constexpr QRgb BORDER = 0xffd5d9e0;
constexpr QRgb PROBLEM_BAR = 0xffc44545;
constexpr QRgb SHADOW = 0x4d1e283c;
constexpr QRgb FALLBACK = 0x806b7280; // the image fallback glyph
constexpr QRgb SCROLL_THUMB = 0x806b7280;

// font sizes as factors of the default application font
constexpr qreal SCALE_INPUT = 1.30;
constexpr qreal SCALE_TITLE = 1.00;
constexpr qreal SCALE_SUBTITLE = 0.85;
constexpr qreal SCALE_HEADER = 0.80;
constexpr qreal SCALE_GRID_TITLE = 0.85;
constexpr qreal SCALE_GRID_SUBTITLE = 0.80;
constexpr qreal SCALE_DIAGNOSTIC = 0.93;
constexpr qreal SCALE_FOOTER = 0.85;
constexpr qreal SCALE_KEY = 0.80;
constexpr qreal HEADER_LETTER_SPACING = 106; // percent

// metrics in logical pixels
constexpr int BORDER_WIDTH = 1;
constexpr int SHADOW_MARGIN = 32;  // room around the frame for the shadow, at least blur max plus offset
constexpr qreal SHADOW_BLUR = 1.0; // 0 to 1, a fraction of SHADOW_BLUR_MAX
constexpr int SHADOW_BLUR_MAX = 24;
constexpr int SHADOW_OFFSET = 6; // downwards
constexpr int INPUT_PADDING_H = 14;
constexpr int INPUT_PADDING_V = 12;
constexpr int CURSOR_WIDTH = 2;
constexpr int RESULTS_PADDING = 6; // above the first and below the last row
constexpr int HEADER_PADDING_H = 14;
constexpr int HEADER_PADDING_TOP = 8;
constexpr int HEADER_PADDING_BOTTOM = 4;
constexpr int ROW_MARGIN = 6; // between the window edge and a row's background
// the scroll indicator sits in the row margin, clear of the row backgrounds
constexpr int SCROLL_THUMB_WIDTH = 4;
constexpr int SCROLL_THUMB_INSET = 1; // from the right edge
constexpr int SCROLL_TRACK_INSET = 3; // from the top and bottom of the result area
constexpr int SCROLL_THUMB_MIN = 24;
constexpr int ROW_PADDING_H = 8;
constexpr int ROW_PADDING_V = 6;
constexpr int ROW_SPACING = 12; // between icon, text and hint
constexpr int ICON_SIZE = 32;
constexpr int GRID_ICON_SIZE = 48; // icon theme images and the fallback in a grid cell
// the fallback glyph is a diamond outline of this fraction of its image's side
constexpr qreal FALLBACK_SCALE = 0.5;
constexpr qreal FALLBACK_STROKE = 1.5;
constexpr int KEY_PADDING_H = 5;
constexpr int KEY_PADDING_V = 2;
constexpr int KEY_LABEL_GAP = 6;
constexpr int KEY_SEPARATOR_GAP = 3; // around the slash between alternative keys
constexpr int GRID_MARGIN = 6;
constexpr int GRID_GAP = 6; // between cells and between grid rows
constexpr int CELL_MIN_WIDTH = 160;
constexpr int CELL_PADDING = 6;
constexpr int CELL_TITLE_GAP = 5; // between thumbnail and title
constexpr int DIAGNOSTIC_BAR = 3;
constexpr int DIAGNOSTIC_PADDING_LEFT = 10;
constexpr int DIAGNOSTIC_PADDING_RIGHT = 8;
constexpr int DIAGNOSTIC_PADDING_V = 5;
constexpr int DIAGNOSTIC_GAP = 2; // below each diagnostic
constexpr int FOOTER_PADDING_H = 14;
constexpr int FOOTER_PADDING_V = 7;
constexpr int FOOTER_GAP = 18; // between hints
// wider than any footer text, which then measures on one line. QTextLine widths are 26.6 fixed point
constexpr qreal MEASURE_WIDTH = 1 << 20;
// the menu frame fits its widest row within these, longer labels elide
constexpr int MENU_MIN_WIDTH = 260;
constexpr int MENU_MAX_WIDTH = 480;
constexpr int MENU_GAP = 2;
constexpr int MENU_PADDING_V = 4;
constexpr int MENU_ROW_MARGIN = 4;
constexpr int MENU_ROW_PADDING_H = 8;
constexpr int MENU_ROW_PADDING_V = 5;
constexpr int FULL_TEXT_GAP = 2;
constexpr int FULL_TEXT_PADDING_H = 8;
constexpr int FULL_TEXT_PADDING_V = 5;
constexpr int FULL_TEXT_MAX_LINES = 4;

constexpr qreal DIM_OPACITY = 0.45;

// a default font may be sized in pixels instead of points
QFont scaled(const QFont &base, qreal factor) {
    QFont font = base;
    if (base.pointSizeF() > 0) {
        font.setPointSizeF(base.pointSizeF() * factor);
    } else {
        font.setPixelSize(std::max(1, static_cast<int>(std::lround(base.pixelSize() * factor))));
    }
    return font;
}

int text_height(const QFont &font) {
    return static_cast<int>(std::ceil(QFontMetricsF{font}.height()));
}

} // namespace

Theme::Theme(QObject *parent) : QObject(parent) {
    this->bg_window = QColor::fromRgba(BG_WINDOW);
    this->bg_input = QColor::fromRgba(BG_INPUT);
    this->bg_menu = QColor::fromRgba(BG_MENU);
    this->bg_selected = QColor::fromRgba(BG_SELECTED);
    this->bg_key = QColor::fromRgba(BG_KEY);
    this->bg_problem = QColor::fromRgba(BG_PROBLEM);
    this->bg_full_text = QColor::fromRgba(BG_FULL_TEXT);
    this->fg = QColor::fromRgba(FG);
    this->fg_full_text = QColor::fromRgba(FG_FULL_TEXT);
    this->fg_full_text_dim = QColor::fromRgba(FG_FULL_TEXT_DIM);
    this->fg_dim = QColor::fromRgba(FG_DIM);
    this->fg_header = QColor::fromRgba(FG_HEADER);
    this->fg_problem = QColor::fromRgba(FG_PROBLEM);
    this->accent = QColor::fromRgba(ACCENT);
    this->border = QColor::fromRgba(BORDER);
    this->problem_bar = QColor::fromRgba(PROBLEM_BAR);
    this->shadow = QColor::fromRgba(SHADOW);
    this->fallback = QColor::fromRgba(FALLBACK);
    this->scroll_thumb = QColor::fromRgba(SCROLL_THUMB);

    const QFont base = QGuiApplication::font();
    this->font_input = scaled(base, SCALE_INPUT);
    this->font_title = scaled(base, SCALE_TITLE);
    this->font_subtitle = scaled(base, SCALE_SUBTITLE);
    this->font_header = scaled(base, SCALE_HEADER);
    this->font_header.setWeight(QFont::DemiBold);
    this->font_header.setCapitalization(QFont::AllUppercase);
    this->font_header.setLetterSpacing(QFont::PercentageSpacing, HEADER_LETTER_SPACING);
    this->font_grid_title = scaled(base, SCALE_GRID_TITLE);
    this->font_grid_subtitle = scaled(base, SCALE_GRID_SUBTITLE);
    this->font_diagnostic = scaled(base, SCALE_DIAGNOSTIC);
    this->font_footer = scaled(base, SCALE_FOOTER);
    this->font_key = scaled(base, SCALE_KEY);

    this->border_width = BORDER_WIDTH;
    this->shadow_margin = SHADOW_MARGIN;
    this->shadow_blur = SHADOW_BLUR;
    this->shadow_blur_max = SHADOW_BLUR_MAX;
    this->shadow_offset = SHADOW_OFFSET;
    this->input_padding_h = INPUT_PADDING_H;
    this->cursor_width = CURSOR_WIDTH;
    this->results_padding = RESULTS_PADDING;
    this->header_padding_h = HEADER_PADDING_H;
    this->header_padding_top = HEADER_PADDING_TOP;
    this->row_margin = ROW_MARGIN;
    this->scroll_thumb_width = SCROLL_THUMB_WIDTH;
    this->scroll_thumb_inset = SCROLL_THUMB_INSET;
    this->scroll_track_inset = SCROLL_TRACK_INSET;
    this->scroll_thumb_min = SCROLL_THUMB_MIN;
    this->row_padding_h = ROW_PADDING_H;
    this->row_spacing = ROW_SPACING;
    this->icon_size = ICON_SIZE;
    this->grid_icon_size = GRID_ICON_SIZE;
    this->fallback_scale = FALLBACK_SCALE;
    this->fallback_stroke = FALLBACK_STROKE;
    this->key_padding_h = KEY_PADDING_H;
    this->key_padding_v = KEY_PADDING_V;
    this->key_label_gap = KEY_LABEL_GAP;
    this->key_separator_gap = KEY_SEPARATOR_GAP;
    this->grid_margin = GRID_MARGIN;
    this->grid_gap = GRID_GAP;
    this->cell_min_width = CELL_MIN_WIDTH;
    this->cell_padding = CELL_PADDING;
    this->cell_title_gap = CELL_TITLE_GAP;
    this->diagnostic_bar = DIAGNOSTIC_BAR;
    this->diagnostic_padding_left = DIAGNOSTIC_PADDING_LEFT;
    this->diagnostic_padding_right = DIAGNOSTIC_PADDING_RIGHT;
    this->diagnostic_padding_v = DIAGNOSTIC_PADDING_V;
    this->diagnostic_gap = DIAGNOSTIC_GAP;
    this->footer_padding_h = FOOTER_PADDING_H;
    this->footer_gap = FOOTER_GAP;
    this->menu_padding_v = MENU_PADDING_V;
    this->menu_row_margin = MENU_ROW_MARGIN;
    this->menu_row_padding_h = MENU_ROW_PADDING_H;
    this->dim_opacity = DIM_OPACITY;
    this->menu_min_width = MENU_MIN_WIDTH;
    this->menu_max_width = MENU_MAX_WIDTH;
    this->menu_gap = MENU_GAP;
    this->full_text_gap = FULL_TEXT_GAP;
    this->full_text_max_lines = FULL_TEXT_MAX_LINES;
    this->full_text_inset_h = BORDER_WIDTH + FULL_TEXT_PADDING_H;
    this->full_text_inset_v = BORDER_WIDTH + FULL_TEXT_PADDING_V;

    this->line_height_title = text_height(this->font_title);
    this->line_height_subtitle = text_height(this->font_subtitle);
    this->input_height = text_height(this->font_input) + 2 * INPUT_PADDING_V;
    this->header_height = text_height(this->font_header) + HEADER_PADDING_TOP + HEADER_PADDING_BOTTOM;
    this->list_row_height =
        std::max(ICON_SIZE, text_height(this->font_title) + text_height(this->font_subtitle)) + 2 * ROW_PADDING_V;
    this->cell_text_height =
        CELL_TITLE_GAP + text_height(this->font_grid_title) + text_height(this->font_grid_subtitle) + 2 * CELL_PADDING;
    this->menu_row_height =
        std::max(text_height(this->font_title), text_height(this->font_footer)) + 2 * MENU_ROW_PADDING_V;
    const int key_height = text_height(this->font_key) + 2 * KEY_PADDING_V;
    this->footer_height = BORDER_WIDTH + std::max(key_height, text_height(this->font_footer)) + 2 * FOOTER_PADDING_V;
}

int Theme::diagnostic_height(const QString &text, int window_width) const {
    const int text_width = window_width -
                           2 * BORDER_WIDTH -
                           2 * ROW_MARGIN -
                           DIAGNOSTIC_BAR -
                           DIAGNOSTIC_PADDING_LEFT -
                           DIAGNOSTIC_PADDING_RIGHT;

    // the same wrapping as the delegate's Text, which lays out with design metrics unless it uses
    // Text.NativeRendering
    QTextLayout layout{text, this->font_diagnostic};
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    option.setUseDesignMetrics(true);
    layout.setTextOption(option);
    qreal height = 0;
    layout.beginLayout();
    for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine()) {
        line.setLineWidth(std::max(text_width, 1));
        height += line.height();
    }
    layout.endLayout();

    const int lines_height = std::max(static_cast<int>(std::ceil(height)), text_height(this->font_diagnostic));
    return lines_height + 2 * DIAGNOSTIC_PADDING_V + DIAGNOSTIC_GAP;
}

int Theme::footer_text_width(const QString &text) const {
    // measured like the delegate's Text, see diagnostic_height
    QTextLayout layout{text, this->font_footer};
    QTextOption option;
    option.setWrapMode(QTextOption::NoWrap);
    option.setUseDesignMetrics(true);
    layout.setTextOption(option);
    qreal width = 0;
    layout.beginLayout();
    for (QTextLine line = layout.createLine(); line.isValid(); line = layout.createLine()) {
        // a line lays out only once given a width
        line.setLineWidth(MEASURE_WIDTH);
        width = std::max(width, line.naturalTextWidth());
    }
    layout.endLayout();
    return static_cast<int>(std::ceil(width));
}

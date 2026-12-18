#pragma once

#include <QColor>
#include <QFont>
#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

// colors, fonts and metrics of the window. the values live in theme.cpp, derived metrics follow
// the default application font
class Theme final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QColor bg_window MEMBER bg_window CONSTANT)
    Q_PROPERTY(QColor bg_input MEMBER bg_input CONSTANT)
    Q_PROPERTY(QColor bg_menu MEMBER bg_menu CONSTANT)
    Q_PROPERTY(QColor bg_selected MEMBER bg_selected CONSTANT)
    Q_PROPERTY(QColor bg_key MEMBER bg_key CONSTANT)
    Q_PROPERTY(QColor bg_problem MEMBER bg_problem CONSTANT)
    Q_PROPERTY(QColor bg_full_text MEMBER bg_full_text CONSTANT)
    Q_PROPERTY(QColor fg MEMBER fg CONSTANT)
    Q_PROPERTY(QColor fg_full_text MEMBER fg_full_text CONSTANT)
    Q_PROPERTY(QColor fg_full_text_dim MEMBER fg_full_text_dim CONSTANT)
    Q_PROPERTY(QColor fg_dim MEMBER fg_dim CONSTANT)
    Q_PROPERTY(QColor fg_header MEMBER fg_header CONSTANT)
    Q_PROPERTY(QColor fg_problem MEMBER fg_problem CONSTANT)
    Q_PROPERTY(QColor accent MEMBER accent CONSTANT)
    Q_PROPERTY(QColor border MEMBER border CONSTANT)
    Q_PROPERTY(QColor problem_bar MEMBER problem_bar CONSTANT)
    Q_PROPERTY(QColor shadow MEMBER shadow CONSTANT)
    Q_PROPERTY(QColor scroll_thumb MEMBER scroll_thumb CONSTANT)

    Q_PROPERTY(QFont font_input MEMBER font_input CONSTANT)
    Q_PROPERTY(QFont font_title MEMBER font_title CONSTANT)
    Q_PROPERTY(QFont font_subtitle MEMBER font_subtitle CONSTANT)
    Q_PROPERTY(QFont font_header MEMBER font_header CONSTANT)
    Q_PROPERTY(QFont font_grid_title MEMBER font_grid_title CONSTANT)
    Q_PROPERTY(QFont font_grid_subtitle MEMBER font_grid_subtitle CONSTANT)
    Q_PROPERTY(QFont font_diagnostic MEMBER font_diagnostic CONSTANT)
    Q_PROPERTY(QFont font_footer MEMBER font_footer CONSTANT)
    Q_PROPERTY(QFont font_key MEMBER font_key CONSTANT)

    Q_PROPERTY(int border_width MEMBER border_width CONSTANT)
    Q_PROPERTY(int shadow_margin MEMBER shadow_margin CONSTANT)
    Q_PROPERTY(qreal shadow_blur MEMBER shadow_blur CONSTANT)
    Q_PROPERTY(int shadow_blur_max MEMBER shadow_blur_max CONSTANT)
    Q_PROPERTY(int shadow_offset MEMBER shadow_offset CONSTANT)
    Q_PROPERTY(int input_height MEMBER input_height CONSTANT)
    Q_PROPERTY(int input_padding_h MEMBER input_padding_h CONSTANT)
    Q_PROPERTY(int cursor_width MEMBER cursor_width CONSTANT)
    Q_PROPERTY(int results_padding MEMBER results_padding CONSTANT)
    Q_PROPERTY(int header_padding_h MEMBER header_padding_h CONSTANT)
    Q_PROPERTY(int header_padding_top MEMBER header_padding_top CONSTANT)
    Q_PROPERTY(int row_margin MEMBER row_margin CONSTANT)
    Q_PROPERTY(int scroll_thumb_width MEMBER scroll_thumb_width CONSTANT)
    Q_PROPERTY(int scroll_thumb_inset MEMBER scroll_thumb_inset CONSTANT)
    Q_PROPERTY(int row_padding_h MEMBER row_padding_h CONSTANT)
    Q_PROPERTY(int row_spacing MEMBER row_spacing CONSTANT)
    Q_PROPERTY(int icon_size MEMBER icon_size CONSTANT)
    Q_PROPERTY(int key_padding_h MEMBER key_padding_h CONSTANT)
    Q_PROPERTY(int key_padding_v MEMBER key_padding_v CONSTANT)
    Q_PROPERTY(int key_label_gap MEMBER key_label_gap CONSTANT)
    Q_PROPERTY(int key_separator_gap MEMBER key_separator_gap CONSTANT)
    Q_PROPERTY(int grid_margin MEMBER grid_margin CONSTANT)
    Q_PROPERTY(int grid_gap MEMBER grid_gap CONSTANT)
    Q_PROPERTY(int cell_padding MEMBER cell_padding CONSTANT)
    Q_PROPERTY(int cell_title_gap MEMBER cell_title_gap CONSTANT)
    Q_PROPERTY(int diagnostic_bar MEMBER diagnostic_bar CONSTANT)
    Q_PROPERTY(int diagnostic_padding_left MEMBER diagnostic_padding_left CONSTANT)
    Q_PROPERTY(int diagnostic_padding_right MEMBER diagnostic_padding_right CONSTANT)
    Q_PROPERTY(int diagnostic_padding_v MEMBER diagnostic_padding_v CONSTANT)
    Q_PROPERTY(int diagnostic_gap MEMBER diagnostic_gap CONSTANT)
    Q_PROPERTY(int footer_padding_h MEMBER footer_padding_h CONSTANT)
    Q_PROPERTY(int footer_gap MEMBER footer_gap CONSTANT)
    Q_PROPERTY(int footer_height MEMBER footer_height CONSTANT)
    Q_PROPERTY(int menu_padding_v MEMBER menu_padding_v CONSTANT)
    Q_PROPERTY(int menu_row_margin MEMBER menu_row_margin CONSTANT)
    Q_PROPERTY(int menu_row_padding_h MEMBER menu_row_padding_h CONSTANT)
    Q_PROPERTY(int menu_row_height MEMBER menu_row_height CONSTANT)
    Q_PROPERTY(int full_text_inset_h MEMBER full_text_inset_h CONSTANT)
    Q_PROPERTY(int full_text_inset_v MEMBER full_text_inset_v CONSTANT)
    Q_PROPERTY(int full_text_max_lines MEMBER full_text_max_lines CONSTANT)
    Q_PROPERTY(int line_height_title MEMBER line_height_title CONSTANT)
    Q_PROPERTY(int line_height_subtitle MEMBER line_height_subtitle CONSTANT)

public:
    QColor bg_window;
    QColor bg_input;
    QColor bg_menu;
    QColor bg_selected;
    QColor bg_key;
    QColor bg_problem;
    QColor bg_full_text; // the footer's full-text block
    QColor fg;
    QColor fg_full_text;     // the block's title
    QColor fg_full_text_dim; // the block's subtitle
    QColor fg_dim;
    QColor fg_header;
    QColor fg_problem;
    QColor accent;
    QColor border;
    QColor problem_bar;
    QColor shadow;
    QColor scroll_thumb;

    QFont font_input;
    QFont font_title;
    QFont font_subtitle;
    QFont font_header;
    QFont font_grid_title;
    QFont font_grid_subtitle;
    QFont font_diagnostic;
    QFont font_footer;
    QFont font_key;

    int border_width = 0;
    int shadow_margin = 0;
    qreal shadow_blur = 0;
    int shadow_blur_max = 0;
    int shadow_offset = 0;
    int input_height = 0;
    int input_padding_h = 0;
    int cursor_width = 0;
    int results_padding = 0;
    int header_padding_h = 0;
    int header_padding_top = 0;
    int row_margin = 0;
    int scroll_thumb_width = 0;
    int scroll_thumb_inset = 0; // from the right edge
    int row_padding_h = 0;
    int row_spacing = 0;
    int icon_size = 0;
    int key_padding_h = 0;
    int key_padding_v = 0;
    int key_label_gap = 0;
    int key_separator_gap = 0;
    int grid_margin = 0;
    int grid_gap = 0;
    int cell_padding = 0;
    int cell_title_gap = 0;
    int diagnostic_bar = 0;
    int diagnostic_padding_left = 0;
    int diagnostic_padding_right = 0;
    int diagnostic_padding_v = 0;
    int diagnostic_gap = 0;
    int footer_padding_h = 0;
    int footer_gap = 0;
    int menu_padding_v = 0; // above the first and below the last menu row
    int menu_row_margin = 0;
    int menu_row_padding_h = 0;
    int full_text_max_lines = 0; // of the title and of the subtitle each

    // derived from the fonts and the values above
    int menu_row_height = 0;
    // between the full-text label's frame edge and its texts, the border included. the vertical
    // one also sets the footer's full-text block apart from the result area above it
    int full_text_inset_h = 0;
    int full_text_inset_v = 0;
    int footer_height = 0; // the key legend, its top border included
    // of the primary font alone. as a fixed line height they keep wrapped text from growing with
    // the metrics of whatever fallback fonts its glyphs pull in
    int line_height_title = 0;
    int line_height_subtitle = 0;

    // C++ only
    qreal dim_opacity = 1;  // of the other items while the action menu is open
    int menu_min_width = 0; // of the menu frame
    int menu_max_width = 0;
    int menu_gap = 0;      // between a grid cell and its menu
    int full_text_gap = 0; // between an item and its full-text label
    int header_height = 0;
    int list_row_height = 0;
    int cell_min_width = 0;
    int cell_text_height = 0; // a grid cell without its thumbnail
    int grid_icon_size = 0;
    int scroll_track_inset = 0; // from the top and bottom of the result area
    int scroll_thumb_min = 0;   // length
    QColor fallback;            // of the image fallback glyph
    qreal fallback_scale = 0;   // glyph size as a fraction of the fallback image's side
    qreal fallback_stroke = 0;

    // reads the default application font, which needs the QGuiApplication
    explicit Theme(QObject *parent = nullptr);

    // a diagnostic row's height for text wrapped at the row width of a window this wide
    int diagnostic_height(const QString &text, int window_width) const;

    // a footer text's unelided width, rounded up. a Text's implicitWidth is fractional, and
    // layouts round the width they give it, which can fall short of it and elide
    int footer_text_width(const QString &text) const;

    Theme(const Theme &) = delete;
    Theme &operator=(const Theme &) = delete;
};

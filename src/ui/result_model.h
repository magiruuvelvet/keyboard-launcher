#pragma once

#include "core/selection.h"
#include "core/types.h"
#include "ui/result_rows.h"

#include <QAbstractListModel>
#include <QColor>
#include <QHash>
#include <QList>
#include <QPointer>
#include <QQuickItem>
#include <QString>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

#include <span>
#include <vector>

class ImageCache;
class Theme;
struct host;
struct result_item;

// typed value types let qmlsc compile the delegate bindings that read them to C++

// a key cap or the separator between alternative keys of a footer hint
struct footer_part final {
    Q_GADGET
    QML_VALUE_TYPE(footer_part)
    Q_PROPERTY(QString text MEMBER text)
    Q_PROPERTY(bool is_key MEMBER is_key)

public:
    QString text;
    bool is_key = false;

    bool operator==(const footer_part &) const = default;
};

struct footer_hint final {
    Q_GADGET
    QML_VALUE_TYPE(footer_hint)
    Q_PROPERTY(QList<footer_part> keys MEMBER keys)
    Q_PROPERTY(QString label MEMBER label)
    Q_PROPERTY(QString detail MEMBER detail)
    Q_PROPERTY(bool has_detail MEMBER has_detail)
    Q_PROPERTY(int detail_width MEMBER detail_width)

public:
    QList<footer_part> keys;
    QString label;
    // item text shown in place of the label, elided down to the label's width
    QString detail;
    bool has_detail = false;
    int detail_width = 0; // see ResultModel::footer_text_width

    bool operator==(const footer_hint &) const = default;
};

// an item of a grid row
struct grid_cell final {
    Q_GADGET
    QML_VALUE_TYPE(grid_cell)
    Q_PROPERTY(QString title MEMBER title)
    Q_PROPERTY(QString subtitle MEMBER subtitle)
    Q_PROPERTY(bool has_subtitle MEMBER has_subtitle)
    Q_PROPERTY(QString image MEMBER image)
    Q_PROPERTY(int image_width MEMBER image_width)
    Q_PROPERTY(int image_height MEMBER image_height)
    Q_PROPERTY(QColor background MEMBER background)
    Q_PROPERTY(qreal opacity MEMBER opacity)
    Q_PROPERTY(int border_width MEMBER border_width)

public:
    QString title;
    QString subtitle;
    bool has_subtitle = false;
    QString image;
    int image_width = 0;
    int image_height = 0;
    QColor background;
    qreal opacity = 1.0;
    int border_width = 0; // of the accent border, 0 without a highlight

    bool operator==(const grid_cell &) const = default;
};

// where the selected item is in the rows
struct row_place final {
    u32 row = 0;
    u32 header = 0; // of the item's section
    u32 column = 0; // within a grid row, 0 in a list
    bool grid = false;
    bool first = false; // the row holds the section's first item
};

// the result area: header, diagnostic, list and grid rows read from the host, plus the footer
// hints of the selected item and the heights the window follows
class ResultModel final : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("created by the host")

    Q_PROPERTY(int separator_height READ separator_height NOTIFY layout_changed)
    Q_PROPERTY(int viewport_height READ viewport_height NOTIFY layout_changed)
    Q_PROPERTY(int footer_height READ footer_height NOTIFY layout_changed)
    Q_PROPERTY(int detail_height READ detail_height NOTIFY layout_changed)
    Q_PROPERTY(QList<footer_hint> footer READ footer NOTIFY footer_changed)
    // the view's scroll position, bound from QML
    Q_PROPERTY(qreal content_y READ content_y WRITE set_content_y NOTIFY content_y_changed)
    // the view's originY and contentHeight, bound from QML. the view estimates both for rows it
    // hasn't laid out, its scroll range follows them
    Q_PROPERTY(qreal view_origin_y READ view_origin_y WRITE set_view_origin_y)
    Q_PROPERTY(qreal view_content_height READ view_content_height WRITE set_view_content_height)
    // the scroll indicator's thumb in the result area's coordinates
    Q_PROPERTY(bool scroll_thumb_visible READ scroll_thumb_visible NOTIFY scroll_thumb_changed)
    Q_PROPERTY(int scroll_thumb_y READ scroll_thumb_y NOTIFY scroll_thumb_changed)
    Q_PROPERTY(int scroll_thumb_height READ scroll_thumb_height NOTIFY scroll_thumb_changed)

    const Theme *theme;
    ImageCache *images;
    // hidden Texts owned by the window, set up like the delegates' own
    QPointer<QQuickItem> footer_probe;
    QPointer<QQuickItem> diagnostic_probe;
    const host *h = nullptr;
    std::vector<result_row> rows;
    std::vector<int> heights; // per row
    int width = 0;            // of the frame, without the shadow margin
    int max_height = 0;       // of the frame
    u32 columns = 1;
    int cell_width = 0;
    int cell_height = 0;
    int thumb_height = 0;
    int content_height = 0;
    int viewport = 0;
    int detail = 0; // the detail block as shown, at most what is left below the height cap
    int detail_wanted = 0;
    selection shown_selection; // position only, what data() renders
    QList<footer_hint> hints;
    bool menu_open = false;
    qreal scroll_y = 0;
    qreal view_origin = 0;
    qreal view_extent = 0;
    rows_thumb scroll_thumb;
    bool scroll_thumb_shown = false;

    qreal opacity(bool selected) const;

    void build(std::vector<result_row> *next, std::vector<int> *next_heights) const;
    void apply(std::vector<result_row> next, std::vector<int> next_heights);
    selection take_selection();
    void repaint_selection(const selection &old);
    void refresh_footer();
    void refresh_layout();
    int legend_height() const;
    void refresh_scroll_thumb();
    void row_changed(u32 row);
    void all_rows_changed();
    void images_ready();
    bool row_selected(const result_row &row, u32 item) const;
    // the unelided width of text in the footer font, rounded up. 0 without a probe. a Text's
    // implicitWidth is fractional, and layouts round the width they give it, which can fall short
    // of it and elide
    int footer_text_width(const QString &text) const;
    // a diagnostic row's height for text wrapped at the row's width. paddings alone without a probe
    int diagnostic_height(const QString &text) const;
    QString list_hint(const result_item &item) const;
    bool completes_to_query(const result_item &item) const;
    int list_hint_width(const QString &text) const;
    QList<grid_cell> cells(const result_row &row) const;

public:
    enum {
        ROLE_KIND = Qt::UserRole + 1,
        ROLE_ROW_HEIGHT,
        ROLE_TEXT,
        ROLE_TEXT_COLOR,
        ROLE_TITLE,
        ROLE_SUBTITLE,
        ROLE_HAS_SUBTITLE,
        ROLE_BACKGROUND,
        ROLE_HINT,
        ROLE_HINT_KEY,
        ROLE_HAS_HINT,
        ROLE_HINT_WIDTH,
        ROLE_HINT_COLOR,
        ROLE_CELLS,
        ROLE_CELL_WIDTH,
        ROLE_CELL_HEIGHT,
        ROLE_THUMB_HEIGHT,
        ROLE_OPACITY,
        ROLE_IMAGE,
        ROLE_IMAGE_WIDTH,
        ROLE_IMAGE_HEIGHT,
        ROLE_HIGHLIGHTED,
    };

    // images outlives the model
    explicit ResultModel(const Theme *theme, ImageCache *images, QObject *parent = nullptr);

    // hidden Texts read back to measure texts in the footer font and diagnostic rows
    void set_text_probes(QQuickItem *footer, QQuickItem *diagnostic);

    // rebuilds every row for a window of the frame width and height cap
    void reset(const host *h, int width, int max_height);

    // follows the host's sections and selection
    void update();

    // the host diagnostics changed, possibly keeping their count
    void update_host_diagnostics();

    // items of an instance's section got a new image
    void update_images(u32 instance, std::span<const u32> items);

    // dims every row but the selected item, and switches the footer to the menu's keys
    void set_menu_open(bool open);

    // the footer's full-text block above the key legend, 0 without one. it grows the window up to
    // the height cap, beyond which the result area gives up its room
    void set_detail_height(int height);

    // the items of instance whose rows overlap [top, bottom) in content coordinates
    void visible_items(u32 instance, f64 top, f64 bottom, std::vector<u32> *out) const;

    // false without a selected item in the rows
    bool selected_place(row_place *out) const;

    // the item under the point (x, y) of a row's delegate, which is width wide. false over a
    // header, a diagnostic or empty space
    bool hit_item(u32 row, qreal x, qreal y, qreal width, u32 *instance, u32 *item) const;

    qreal content_y() const;
    void set_content_y(qreal y);
    qreal view_origin_y() const;
    void set_view_origin_y(qreal y);
    qreal view_content_height() const;
    void set_view_content_height(qreal height);

    bool scroll_thumb_visible() const;
    int scroll_thumb_y() const;
    int scroll_thumb_height() const;

    u32 grid_columns() const;
    int grid_cell_width() const;

    // the whole window, including the shadow margin
    int window_height() const;

    int separator_height() const;
    int viewport_height() const;
    // the key legend plus the detail block
    int footer_height() const;
    int detail_height() const;
    QList<footer_hint> footer() const;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    ResultModel(const ResultModel &) = delete;
    ResultModel &operator=(const ResultModel &) = delete;

signals:
    void layout_changed();
    void footer_changed();
    void content_y_changed();
    void scroll_thumb_changed();
};

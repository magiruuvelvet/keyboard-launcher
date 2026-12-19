#include "ui/image_provider.h"

#include "core/log.h"
#include "ui/text.h"
#include "ui/theme.h"

#include <QEvent>
#include <QFont>
#include <QFontMetricsF>
#include <QIcon>
#include <QImageIOHandler>
#include <QImageReader>
#include <QMetaObject>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QPointF>
#include <QQmlEngine>
#include <QQuickImageProvider>
#include <QRectF>
#include <QSize>
#include <QSizeF>
#include <QWindow>

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <new>
#include <utility>

namespace {

const QString PROVIDER_ID = QStringLiteral("kbl");

// decoded images beyond this are evicted, least recently looked up first
constexpr std::size_t BUDGET_BYTES = 64u << 20;

class ImageProvider final : public QQuickImageProvider {
    ImageCache *cache;

public:
    explicit ImageProvider(ImageCache *cache) : QQuickImageProvider(QQuickImageProvider::Image), cache(cache) {}

    QImage requestImage(const QString &id, QSize *size, const QSize &) override {
        bool ok = false;
        const u32 at = id.toUInt(&ok);
        const QImage found = ok ? this->cache->image(at) : QImage{};
        if (size != nullptr) {
            *size = found.size();
        }
        return found;
    }
};

QString source_of(u32 id) {
    return QStringLiteral("image://%1/%2").arg(PROVIDER_ID).arg(id);
}

int physical(int logical, qreal ratio) {
    return static_cast<int>(std::ceil(logical * ratio));
}

// the image's own size in logical pixels, which the delegate shows it at
image_view view_of(u32 id, const QImage &image) {
    const QSizeF size = image.deviceIndependentSize();
    return image_view{
        source_of(id),
        std::max(1, static_cast<int>(std::lround(size.width()))),
        std::max(1, static_cast<int>(std::lround(size.height()))),
    };
}

QImage paint_fallback(const Theme &theme, int side, qreal ratio) {
    QImage image{physical(side, ratio), physical(side, ratio), QImage::Format_ARGB32_Premultiplied};
    if (image.isNull()) {
        return image;
    }
    image.fill(Qt::transparent);
    image.setDevicePixelRatio(ratio);

    QPainter painter{&image};
    painter.setRenderHint(QPainter::Antialiasing);
    QPen pen{theme.fallback};
    pen.setWidthF(theme.fallback_stroke);
    pen.setJoinStyle(Qt::MiterJoin);
    painter.setPen(pen);
    const qreal center = side / 2.0;
    const qreal radius = side * theme.fallback_scale / 2.0;
    const QPointF diamond[] = {
        {center, center - radius},
        {center + radius, center},
        {center, center + radius},
        {center - radius, center},
    };
    painter.drawPolygon(diamond, 4);
    return image;
}

// one line of text, its line height and advance fitted into the square and centered. Qt's font
// merging draws characters the title font lacks from another font
QImage paint_text(const Theme &theme, const QString &text, int side, qreal ratio) {
    QImage image{physical(side, ratio), physical(side, ratio), QImage::Format_ARGB32_Premultiplied};
    if (image.isNull()) {
        return image;
    }
    image.fill(Qt::transparent);
    image.setDevicePixelRatio(ratio);

    QFont font = theme.font_title;
    font.setPixelSize(side);
    const QFontMetricsF metrics{font};
    const qreal height = std::max(metrics.height(), 1.0);
    const qreal width = std::max(metrics.horizontalAdvance(text), 1.0);
    const qreal scale = std::min({side / height, side / width, 1.0});
    font.setPixelSize(std::max(1, static_cast<int>(side * scale)));

    QPainter painter{&image};
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setFont(font);
    painter.setPen(theme.fg);
    painter.drawText(
        QRectF{0, 0, static_cast<qreal>(side), static_cast<qreal>(side)}, Qt::AlignCenter | Qt::TextSingleLine, text);
    return image;
}

// the largest size of the image's aspect ratio inside box. a raster image never grows beyond its
// own size, which would only blur it
QSize fit_size(QSize image, QSize box, bool scalable) {
    if (!scalable && image.width() <= box.width() && image.height() <= box.height()) {
        return image;
    }
    return image.scaled(box, Qt::KeepAspectRatio).expandedTo(QSize{1, 1});
}

// the whole image fitted into box. a null image with error on failure
QImage decode_file(const QString &path, QSize box, QString *error) {
    QImageReader reader{path};
    reader.setAutoTransform(true);
    const QByteArray format = reader.format();
    const bool scalable = format == "svg" || format == "svgz";

    // scaling while decoding is much cheaper for large files and renders vector images at their
    // final size, but it applies before an EXIF rotation, which would swap the sides
    const QSize full = reader.size();
    if (full.isValid() && reader.transformation() == QImageIOHandler::TransformationNone) {
        reader.setScaledSize(fit_size(full, box, scalable));
    }
    QImage image = reader.read();
    if (image.isNull()) {
        *error = reader.errorString();
        return image;
    }

    const QSize target = fit_size(image.size(), box, scalable);
    return target == image.size() ? image : image.scaled(target, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

} // namespace

ImageCache::ImageCache(const Theme *theme, QObject *parent) : QObject(parent), theme(theme) {
    const std::lock_guard<std::mutex> lock{this->mutex};
    this->add_fallbacks();
}

ImageCache::~ImageCache() {
    this->pool.clear();
    this->pool.waitForDone();
}

u32 ImageCache::add_entry(std::string key, std::string_view ref) {
    const u32 id = this->next_id++;
    image_entry &entry = this->entries[id];

    // a fallback has no key and is never looked up by one
    entry.key = key;
    entry.ref.assign(ref);
    if (!key.empty()) {
        this->ids.emplace(std::move(key), id);
    }
    return id;
}

void ImageCache::add_fallbacks() {
    const auto add = [this](int side) {
        const u32 id = this->add_entry({}, {});
        image_entry &entry = this->entries[id];
        entry.state = image_state::ready;
        entry.pinned = true;
        entry.image = paint_fallback(*this->theme, side, this->ratio);
        return id;
    };
    this->fallback_list = add(this->theme->icon_size);
    this->fallback_grid = add(this->theme->grid_icon_size);
}

void ImageCache::store(u32 id, QImage image) {
    const auto found = this->entries.find(id);
    if (found == this->entries.end()) {
        return;
    }
    image_entry &entry = found->second;
    this->bytes += static_cast<std::size_t>(image.sizeInBytes());
    entry.image = std::move(image);
    entry.state = image_state::ready;
    entry.used = ++this->clock;
    this->evict();
}

// keeps the newest image even when it alone exceeds the budget
void ImageCache::evict() {
    while (this->bytes > BUDGET_BYTES) {
        auto oldest = this->entries.end();
        for (auto it = this->entries.begin(); it != this->entries.end(); ++it) {
            const image_entry &entry = it->second;
            if (entry.state == image_state::ready &&
                !entry.pinned &&
                (oldest == this->entries.end() || entry.used < oldest->second.used)) {
                oldest = it;
            }
        }
        if (oldest == this->entries.end() || oldest->second.used == this->clock) {
            return;
        }
        this->bytes -= static_cast<std::size_t>(oldest->second.image.sizeInBytes());
        this->ids.erase(oldest->second.key);
        this->entries.erase(oldest);
    }
}

void ImageCache::decode(u32 id, std::string_view ref, int width, int height) {
    const QString path = ui_qstring(ref);
    const QSize box{physical(width, this->ratio), physical(height, this->ratio)};
    const qreal ratio = this->ratio;
    const u64 started = this->epoch;

    this->pool.start([this, id, started, path, box, ratio] {
        QString error;
        QImage image = decode_file(path, box, &error);
        image.setDevicePixelRatio(ratio);

        // the destructor waits for the pool, and Qt drops the call if the cache is gone by then
        QMetaObject::invokeMethod(
            this,
            [this, id, started, image = std::move(image), error = std::move(error)]() mutable {
                this->finish(id, started, std::move(image), std::move(error));
            },
            Qt::QueuedConnection);
    });
}

void ImageCache::finish(u32 id, u64 started, QImage image, QString error) {
    std::string failed;
    {
        const std::lock_guard<std::mutex> lock{this->mutex};
        const auto found = this->entries.find(id);
        if (started != this->epoch || found == this->entries.end()) {
            return;
        }
        if (image.isNull()) {
            found->second.state = image_state::failed;
            failed = found->second.ref;
        } else {
            this->ready.push_back(found->second.ref);
            this->store(id, std::move(image));
        }
    }

    if (!failed.empty()) {
        log_print("", "cannot load image '{}': {}", failed, error.toStdString());
        return;
    }

    // one notification for the decodes that finish in the same event loop pass
    if (!this->notify_queued) {
        this->notify_queued = true;
        QMetaObject::invokeMethod(
            this,
            [this] {
                this->notify_queued = false;
                emit this->images_ready();
            },
            Qt::QueuedConnection);
    }
}

// expects the lock held
void ImageCache::reset_entries() {
    ++this->epoch;
    this->entries.clear();
    this->ids.clear();
    this->bytes = 0;
    this->ready.clear();
    this->add_fallbacks();
}

void ImageCache::clear() {
    this->pool.clear();
    {
        const std::lock_guard<std::mutex> lock{this->mutex};
        this->reset_entries();
    }
    emit this->cleared();
}

void ImageCache::set_thumb_size(int width, int height) {
    if (width == this->thumb_width && height == this->thumb_height) {
        return;
    }
    this->thumb_width = width;
    this->thumb_height = height;
    this->clear();
}

void ImageCache::follow_window(QWindow *window) {
    window->installEventFilter(this);
}

// a hidden window only guesses its ratio, on Wayland the real fractional scale arrives once it is
// mapped. the change event also covers moving to a screen of another scale
bool ImageCache::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::DevicePixelRatioChange || event->type() == QEvent::Expose) {
        const QWindow *window = qobject_cast<const QWindow *>(watched);
        if (window != nullptr && window->isExposed()) {
            this->set_device_pixel_ratio(window->devicePixelRatio());
        }
    }
    return false;
}

void ImageCache::set_device_pixel_ratio(qreal ratio) {
    if (ratio == this->ratio || ratio <= 0) {
        return;
    }
    this->ratio = ratio;
    this->clear();
}

image_view ImageCache::lookup(const item_image &item, image_place place) {
    const std::string &ref = item.ref;
    const bool grid = place == image_place::grid;
    const bool file = item.kind == image_kind::file;
    const int side = grid ? this->theme->grid_icon_size : this->theme->icon_size;
    // a file image in a grid cell may take the whole thumbnail area
    const int width = grid && file ? this->thumb_width : side;
    const int height = grid && file ? this->thumb_height : side;

    const std::lock_guard<std::mutex> lock{this->mutex};
    const image_view fallback{source_of(grid ? this->fallback_grid : this->fallback_list), side, side};
    if (item.kind == image_kind::none || ref.empty() || width <= 0 || height <= 0) {
        return fallback;
    }

    std::string key = fmt::format("{}x{} {} {}", width, height, static_cast<int>(item.kind), ref);
    if (const auto found = this->ids.find(key); found != this->ids.end()) {
        const auto entry = this->entries.find(found->second);
        if (entry == this->entries.end() || entry->second.state != image_state::ready) {
            return fallback;
        }
        entry->second.used = ++this->clock;
        return view_of(found->second, entry->second.image);
    }

    const u32 id = this->add_entry(std::move(key), ref);
    if (file) {
        this->decode(id, ref, width, height);
        return fallback;
    }

    // painted on the UI thread: a script's first glyph blocks while Qt resolves its fallback font
    if (item.kind == image_kind::text) {
        QImage image = paint_text(*this->theme, ui_qstring(ref), side, this->ratio);
        if (image.isNull()) {
            this->entries[id].state = image_state::failed;
            return fallback;
        }
        const image_view view = view_of(id, image);
        this->store(id, std::move(image));
        return view;
    }

    const QIcon icon = QIcon::fromTheme(ui_qstring(ref));
    QImage image = icon.isNull() ? QImage{} : icon.pixmap(QSize{side, side}, this->ratio).toImage();
    if (image.isNull()) {
        this->entries[id].state = image_state::failed;
        log_print("", "cannot load image '{}': not in the icon theme", ref);
        return fallback;
    }
    // an icon may come out smaller than asked for, when the theme has no larger size
    image.setDevicePixelRatio(this->ratio);
    const image_view view = view_of(id, image);
    this->store(id, std::move(image));
    return view;
}

std::vector<std::string> ImageCache::take_ready() {
    std::vector<std::string> out;
    const std::lock_guard<std::mutex> lock{this->mutex};
    out.swap(this->ready);
    return out;
}

QImage ImageCache::image(u32 id) const {
    const std::lock_guard<std::mutex> lock{this->mutex};
    const auto found = this->entries.find(id);
    if (found == this->entries.end() || found->second.state != image_state::ready) {
        return QImage{};
    }
    return found->second.image;
}

bool image_provider_install(QQmlEngine *engine, ImageCache *cache) {
    ImageProvider *provider = new (std::nothrow) ImageProvider{cache};
    if (provider == nullptr) {
        return false;
    }
    engine->addImageProvider(PROVIDER_ID, provider);
    return true;
}

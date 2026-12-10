#pragma once

#include "core/results.h"
#include "core/types.h"

#include <QImage>
#include <QObject>
#include <QString>
#include <QThreadPool>

#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class QEvent;
class QQmlEngine;
class QWindow;
class Theme;

enum class image_place {
    list, // the icon slot of a list row
    grid, // the thumbnail area of a grid cell
};

// what a delegate shows: an image source and its logical size, centered in the slot. images are
// fitted whole into the slot, a raster image never beyond its own size, and nothing fills the rest
struct image_view final {
    QString source;
    int width = 0;
    int height = 0;
};

enum class image_state {
    pending,
    ready,
    failed,
};

struct image_entry final {
    std::string key;
    std::string ref;
    image_state state = image_state::pending;
    QImage image;
    bool pinned = false; // a fallback, never evicted
    u64 used = 0;        // last lookup, for eviction
};

// decoded item images and the fallback glyph, served to QML through the image provider. files
// decode on a thread pool, icon theme names on the main thread, since QIcon is GUI thread only,
// and text images paint on the main thread. every function except image is main thread only
class ImageCache final : public QObject {
    Q_OBJECT

    const Theme *theme;
    // guards entries and ids, which the image provider reads from QML's loader threads
    mutable std::mutex mutex;
    std::unordered_map<u32, image_entry> entries;
    std::unordered_map<std::string, u32> ids; // by slot size, kind and reference
    u32 next_id = 1;
    u32 fallback_list = 0;
    u32 fallback_grid = 0;
    u64 epoch = 0; // decodes started before a clear are dropped
    u64 clock = 0;
    std::size_t bytes = 0; // of the evictable images
    int thumb_width = 0;
    int thumb_height = 0;
    qreal ratio = 1;
    std::vector<std::string> ready; // file paths decoded since take_ready
    bool notify_queued = false;
    QThreadPool pool;

    u32 add_entry(std::string key, std::string_view ref);
    void add_fallbacks();
    void store(u32 id, QImage image);
    void evict();
    void decode(u32 id, std::string_view ref, int width, int height);
    void finish(u32 id, u64 started, QImage image, QString error);
    void reset_entries();

public:
    explicit ImageCache(const Theme *theme, QObject *parent = nullptr);
    // waits for running decodes
    ~ImageCache() override;

    // both drop every image when the value changes
    void set_thumb_size(int width, int height);
    void set_device_pixel_ratio(qreal ratio);

    // follows the device pixel ratio of the window the images render in
    void follow_window(QWindow *window);
    bool eventFilter(QObject *watched, QEvent *event) override;

    // drops every image, which picks up changed files
    void clear();

    // an item's image, or the fallback while it decodes, when it fails or for no image. an image
    // not seen before starts decoding
    image_view lookup(const item_image &image, image_place place);

    // the file paths whose images got ready since the last call
    std::vector<std::string> take_ready();

    // any thread. a null image for an unknown or evicted id
    QImage image(u32 id) const;

    ImageCache(const ImageCache &) = delete;
    ImageCache &operator=(const ImageCache &) = delete;

signals:
    // take_ready has references
    void images_ready();
    // every source handed out before is invalid
    void cleared();
};

// registers the provider that serves cache's images.
// the engine owns the provider, cache must outlive the engine's image requests.
bool image_provider_install(QQmlEngine *engine, ImageCache *cache);

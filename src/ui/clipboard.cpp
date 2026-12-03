#include "ui/clipboard.h"

#include "core/log.h"

#include <QByteArray>
#include <QClipboard>
#include <QGuiApplication>
#include <QMetaType>
#include <QMimeData>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <algorithm>
#include <climits>
#include <cstddef>
#include <new>
#include <string>

namespace {

const QString MIME_TEXT_UTF8 = QStringLiteral("text/plain;charset=utf-8");
// the generic name lets the platform offer its own text targets, such as UTF8_STRING on X11
const QString MIME_TEXT = QStringLiteral("text/plain");
const QString MIME_PASSWORD_HINT = QStringLiteral("x-kde-passwordManagerHint");
const QByteArray PASSWORD_HINT_SECRET = QByteArrayLiteral("secret");

// serves its text from one buffer it owns, since QMimeData::setData keeps implicitly shared
// copies that can't be overwritten reliably. the platform clipboard deletes it once the
// selection is given up or taken over
class TextMimeData final : public QMimeData {
    std::string text;
    bool sensitive;

public:
    explicit TextMimeData(std::string_view text, bool sensitive) : text(text), sensitive(sensitive) {}

    ~TextMimeData() override {
        // volatile keeps the stores from being elided before the buffer is freed
        volatile char *bytes = this->text.data();
        for (std::size_t i = 0; i < this->text.size(); ++i) {
            bytes[i] = 0;
        }
    }

    QStringList formats() const override {
        QStringList out{MIME_TEXT_UTF8, MIME_TEXT};
        if (this->sensitive) {
            out.append(MIME_PASSWORD_HINT);
        }
        return out;
    }

    bool hasFormat(const QString &mime) const override {
        return this->formats().contains(mime);
    }

    TextMimeData(const TextMimeData &) = delete;
    TextMimeData &operator=(const TextMimeData &) = delete;

protected:
    QVariant retrieveData(const QString &mime, QMetaType) const override {
        if (mime == MIME_TEXT_UTF8 || mime == MIME_TEXT) {
            return QByteArray{this->text.data(), static_cast<qsizetype>(this->text.size())};
        }
        if (this->sensitive && mime == MIME_PASSWORD_HINT) {
            return PASSWORD_HINT_SECRET;
        }
        return {};
    }
};

} // namespace

Clipboard::Clipboard() {
    this->clear_timer.setSingleShot(true);

    QObject::connect(&this->clear_timer, &QTimer::timeout, &this->clear_timer, [] {
        // every host copy restarts or stops the timer: still owning means still holding the secret
        QClipboard *clipboard = QGuiApplication::clipboard();
        if (clipboard->ownsClipboard()) {
            clipboard->clear(QClipboard::Clipboard);
        }
    });
}

void Clipboard::copy(std::string_view text, bool sensitive, u32 clear_seconds) {
    this->clear_timer.stop();

    TextMimeData *data = new (std::nothrow) TextMimeData{text, sensitive};
    if (data == nullptr) {
        log_write("", "cannot copy: out of memory");
        return;
    }

    // the clipboard takes ownership
    QGuiApplication::clipboard()->setMimeData(data, QClipboard::Clipboard);

    if (sensitive) {
        const long long ms = std::min<long long>(static_cast<long long>(clear_seconds) * 1000, INT_MAX);
        this->clear_timer.start(static_cast<int>(ms));
    }
}

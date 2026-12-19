#include "plugins/kiten/kiten_dict.h"

#include "core/types.h"
#include "plugins/kiten/kiten_format.h"

#include <libkiten/dictionarymanager.h>
#include <libkiten/dictquery.h>
#include <libkiten/entry.h>
#include <libkiten/entrylist.h>

#include <QByteArray>
#include <QFileInfo>
#include <QStandardPaths>
#include <QString>
#include <QStringList>

#include <cstddef>
#include <mutex>
#include <new>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

struct kiten_dict final {
    DictionaryManager manager;
};

namespace {

// DictFileEdict::doSearch writes process-wide statics, which instances on their own worker threads
// would race on
std::mutex kiten_mutex;

std::string utf8_of(const QString &text) {
    const QByteArray bytes = text.toUtf8();
    return std::string{bytes.constData(), static_cast<std::size_t>(bytes.size())};
}

std::vector<std::string> utf8_list(const QStringList &list) {
    std::vector<std::string> out;
    out.reserve(static_cast<std::size_t>(list.size()));
    for (const QString &text : list) {
        out.push_back(utf8_of(text));
    }
    return out;
}

} // namespace

kiten_dict *kiten_dict_open(std::string *path, kiten_open_status *status) {
    const std::lock_guard<std::mutex> lock{kiten_mutex};

    const QString file = QStandardPaths::locate(QStandardPaths::GenericDataLocation, QStringLiteral("kiten/edict"));
    *path = utf8_of(file);
    if (file.isEmpty()) {
        *status = kiten_open_status::no_dictionary;
        return nullptr;
    }

    // without readable deinflection data, libkiten opens a KMessageBox, a QWidget the host's QGuiApplication can't create from this worker thread
    const QFileInfo vconj{QStandardPaths::locate(QStandardPaths::GenericDataLocation, QStringLiteral("kiten/vconj"))};
    if (!vconj.isFile() || !vconj.isReadable()) {
        *status = kiten_open_status::no_deinflection;
        return nullptr;
    }

    kiten_dict *dict = new (std::nothrow) kiten_dict{};
    if (dict == nullptr) {
        *status = kiten_open_status::refused;
        return nullptr;
    }

    const QString type = QStringLiteral("edict");
    if (!dict->manager.addDictionary(file, type, type)) {
        delete dict;
        *status = kiten_open_status::refused;
        return nullptr;
    }

    *status = kiten_open_status::ok;
    return dict;
}

void kiten_dict_close(kiten_dict *dict) {
    const std::lock_guard<std::mutex> lock{kiten_mutex};
    delete dict;
}

std::vector<kiten_entry> kiten_dict_search(kiten_dict *dict, std::string_view query, u32 cap) {
    const std::lock_guard<std::mutex> lock{kiten_mutex};

    DictQuery dict_query(QString::fromUtf8(query.data(), static_cast<qsizetype>(query.size())));
    dict_query.setMatchType(DictQuery::Beginning);

    EntryList *list = dict->manager.doSearch(dict_query);
    if (list == nullptr) {
        return {};
    }

    // the caller owns the list and its entries
    const auto guard = scope_guard{[list] {
        list->deleteAll();
        delete list;
    }};

    std::vector<kiten_entry> out;
    std::unordered_set<std::string> keys;

    for (const Entry *entry : std::as_const(*list)) {
        if (out.size() >= cap) {
            break;
        }

        // DictFileEdict keeps entries whose line failed to parse, which leaves their fields empty
        kiten_entry converted;
        converted.word = utf8_of(entry->getWord());
        if (converted.word.empty()) {
            continue;
        }

        converted.key = utf8_of(entry->dumpEntry());
        if (!keys.insert(converted.key).second) {
            continue;
        }

        converted.readings = utf8_list(entry->getReadingsList());
        converted.meanings = utf8_list(entry->getMeaningsList());
        out.push_back(std::move(converted));
    }

    return out;
}

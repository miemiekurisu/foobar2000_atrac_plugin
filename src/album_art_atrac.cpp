#include "album_art_atrac.h"

#include "ea3.h"

#include <algorithm>
#include <cstring>
#include <optional>
#include <utility>
#include <vector>

namespace atrac_plugin {
namespace {

constexpr std::uint8_t kPngSignature[8] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
constexpr std::uint8_t kPngIend[8] = {'I', 'E', 'N', 'D', 0xae, 0x42, 0x60, 0x82};

bool guid_equal(const GUID& left, const GUID& right) { return left == right; }

std::optional<std::uint8_t> primary_kind_for_id(const GUID& id) {
    if (guid_equal(id, album_art_ids::cover_front)) {
        return static_cast<std::uint8_t>(3);
    }
    if (guid_equal(id, album_art_ids::cover_back)) {
        return static_cast<std::uint8_t>(4);
    }
    if (guid_equal(id, album_art_ids::disc)) {
        return static_cast<std::uint8_t>(6);
    }
    if (guid_equal(id, album_art_ids::icon)) {
        return static_cast<std::uint8_t>(1);
    }
    if (guid_equal(id, album_art_ids::artist)) {
        return static_cast<std::uint8_t>(8);
    }
    return std::nullopt;
}

bool picture_matches_id(const GUID& id, std::uint8_t kind) {
    const auto primary = primary_kind_for_id(id);
    if (!primary) {
        return false;
    }
    if (*primary == kind) {
        return true;
    }
    if (guid_equal(id, album_art_ids::icon) && (kind == 1 || kind == 2)) {
        return true;
    }
    if (guid_equal(id, album_art_ids::artist) && (kind == 7 || kind == 8)) {
        return true;
    }
    return false;
}

const Ea3Picture* find_picture(const std::vector<Ea3Picture>& pictures,
                               const GUID& id, bool allow_front_fallback) {
    for (const Ea3Picture& picture : pictures) {
        if (picture_matches_id(id, picture.kind)) {
            return &picture;
        }
    }
    if (allow_front_fallback && !pictures.empty() &&
        guid_equal(id, album_art_ids::cover_front)) {
        return &pictures.front();
    }
    return nullptr;
}

bool ends_with(const std::vector<std::uint8_t>& bytes, const std::uint8_t* suffix,
               std::size_t size) {
    return bytes.size() >= size &&
           std::memcmp(bytes.data() + bytes.size() - size, suffix, size) == 0;
}

std::string detect_image_mime(const std::vector<std::uint8_t>& bytes) {
    if (bytes.size() >= 8 &&
        std::memcmp(bytes.data(), kPngSignature, sizeof(kPngSignature)) == 0 &&
        ends_with(bytes, kPngIend, sizeof(kPngIend))) {
        return "image/png";
    }
    static constexpr std::uint8_t kJpegEnd[2] = {0xff, 0xd9};
    if (bytes.size() >= 4 && bytes[0] == 0xff && bytes[1] == 0xd8 &&
        bytes[2] == 0xff && ends_with(bytes, kJpegEnd, 2)) {
        return "image/jpeg";
    }
    if (bytes.size() >= 6 &&
        (std::memcmp(bytes.data(), "GIF87a", 6) == 0 ||
         std::memcmp(bytes.data(), "GIF89a", 6) == 0) &&
        bytes.back() == 0x3b) {
        return "image/gif";
    }
    if (bytes.size() >= 14 && bytes[0] == 'B' && bytes[1] == 'M') {
        return "image/bmp";
    }
    throw exception_album_art_unsupported_format();
}

class album_art_extractor_instance_atrac : public album_art_extractor_instance {
public:
    explicit album_art_extractor_instance_atrac(std::vector<Ea3Picture> pictures)
        : m_pictures(std::move(pictures)) {}

    album_art_data_ptr query(const GUID& p_what, abort_callback& p_abort) override {
        (void)p_abort;
        const Ea3Picture* picture = find_picture(m_pictures, p_what, true);
        if (picture == nullptr || picture->data.empty()) {
            throw exception_album_art_not_found();
        }
        return album_art_data_impl::g_create(picture->data.data(), picture->data.size());
    }

private:
    std::vector<Ea3Picture> m_pictures;
};

struct PendingArt {
    GUID id{};
    bool remove = false;
    std::vector<std::uint8_t> data;
    std::string mime;
};

class album_art_editor_instance_atrac : public album_art_editor_instance_v2 {
public:
    album_art_editor_instance_atrac(std::wstring path, std::vector<Ea3Picture> pictures)
        : m_path(std::move(path)), m_pictures(std::move(pictures)) {}

    album_art_data_ptr query(const GUID& p_what, abort_callback& p_abort) override {
        (void)p_abort;
        for (auto it = m_pending.rbegin(); it != m_pending.rend(); ++it) {
            if (!guid_equal(it->id, p_what)) {
                continue;
            }
            if (it->remove) {
                throw exception_album_art_not_found();
            }
            if (it->data.empty()) {
                throw exception_album_art_not_found();
            }
            return album_art_data_impl::g_create(it->data.data(), it->data.size());
        }

        if (m_remove_all) {
            throw exception_album_art_not_found();
        }
        const Ea3Picture* picture = find_picture(m_pictures, p_what, true);
        if (picture == nullptr || picture->data.empty()) {
            throw exception_album_art_not_found();
        }
        return album_art_data_impl::g_create(picture->data.data(), picture->data.size());
    }

    void set(const GUID& p_what, album_art_data_ptr p_data,
             abort_callback& p_abort) override {
        (void)p_abort;
        if (!primary_kind_for_id(p_what)) {
            throw exception_album_art_unsupported_entry();
        }
        if (p_data.is_empty() || p_data->size() == 0) {
            throw exception_io_data("Empty album art payload");
        }
        const auto* bytes = static_cast<const std::uint8_t*>(p_data->data());
        std::vector<std::uint8_t> data(bytes, bytes + p_data->size());
        std::string mime = detect_image_mime(data);

        remove_pending(p_what);
        PendingArt pending;
        pending.id = p_what;
        pending.data = std::move(data);
        pending.mime = std::move(mime);
        m_pending.push_back(std::move(pending));
    }

    void remove(const GUID& p_what) override {
        if (!primary_kind_for_id(p_what)) {
            return;
        }
        remove_pending(p_what);
        PendingArt pending;
        pending.id = p_what;
        pending.remove = true;
        m_pending.push_back(std::move(pending));
    }

    void remove_all() override {
        m_remove_all = true;
        m_pending.clear();
    }

    void commit(abort_callback& p_abort) override {
        (void)p_abort;
        OmaInfo current;
        std::string error;
        if (!parse_oma_info(m_path, current, error)) {
            throw exception_io_data(error.c_str());
        }

        std::vector<Ea3Frame> frames;
        frames.reserve(current.frames.size() + m_pending.size());
        for (std::size_t index = 0; index < current.frames.size(); ++index) {
            const Ea3Frame& frame = current.frames[index];
            if (frame.id != "APIC") {
                frames.push_back(frame);
                continue;
            }
            const auto picture = picture_from_frame(frame, index);
            if (!picture) {
                frames.push_back(frame);
                continue;
            }
            if (m_remove_all) {
                continue;
            }
            bool replace = false;
            for (const PendingArt& pending : m_pending) {
                if (picture_matches_id(pending.id, picture->kind)) {
                    replace = true;
                    break;
                }
            }
            if (!replace) {
                frames.push_back(frame);
            }
        }

        for (const PendingArt& pending : m_pending) {
            if (pending.remove) {
                continue;
            }
            const auto kind = primary_kind_for_id(pending.id);
            if (!kind) {
                continue;
            }
            frames.push_back(make_apic_frame(pending.mime, *kind, "", pending.data));
        }

        if (!rewrite_oma_tag(m_path, frames, error)) {
            throw exception_io_data(error.c_str());
        }

        OmaInfo updated;
        if (parse_oma_info(m_path, updated, error)) {
            m_pictures = pictures_from_frames(updated.frames);
        }
        m_pending.clear();
        m_remove_all = false;
    }

private:
    void remove_pending(const GUID& id) {
        m_pending.erase(
            std::remove_if(m_pending.begin(), m_pending.end(),
                           [&id](const PendingArt& item) { return guid_equal(item.id, id); }),
            m_pending.end());
    }

    std::wstring m_path;
    std::vector<Ea3Picture> m_pictures;
    std::vector<PendingArt> m_pending;
    bool m_remove_all = false;
};

}  // namespace

bool album_art_extractor_atrac::is_our_path(const char* p_path,
                                            const char* p_extension) {
    (void)p_path;
    return is_supported_extension(p_extension);
}

album_art_extractor_instance_ptr album_art_extractor_atrac::open(
    file_ptr p_filehint, const char* p_path, abort_callback& p_abort) {
    (void)p_filehint;
    const std::wstring native = resolve_native_path(p_path, p_abort);
    OmaInfo info;
    std::string error;
    if (!parse_oma_info(native, info, error)) {
        throw exception_io_data(error.c_str());
    }
    auto pictures = pictures_from_frames(info.frames);
    if (pictures.empty()) {
        throw exception_album_art_not_found();
    }
    return fb2k::service_new<album_art_extractor_instance_atrac>(std::move(pictures));
}

GUID album_art_extractor_atrac::get_guid() { return kComponentGuid; }

bool album_art_editor_atrac::is_our_path(const char* p_path, const char* p_extension) {
    (void)p_path;
    return is_supported_extension(p_extension);
}

album_art_editor_instance_ptr album_art_editor_atrac::open(file_ptr p_filehint,
                                                           const char* p_path,
                                                           abort_callback& p_abort) {
    (void)p_filehint;
    const std::wstring native = resolve_native_path(p_path, p_abort);
    OmaInfo info;
    std::string error;
    if (!parse_oma_info(native, info, error)) {
        throw exception_io_data(error.c_str());
    }
    return fb2k::service_new<album_art_editor_instance_atrac>(
        native, pictures_from_frames(info.frames));
}

GUID album_art_editor_atrac::get_guid() { return kComponentGuid; }

}  // namespace atrac_plugin

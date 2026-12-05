#include "Rhi/Buffer/StructuredBufferPlacer.h"

#include "Rhi/Buffer/StructuredBuffer.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <any>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

// <cxxabi.h> demangling is Itanium-ABI (GCC/Clang) only; MSVC typeid().name()
// is already human-readable, so the plain passthrough below applies there.
#if defined(_MSC_VER) || defined(NDEBUG)
namespace {
    std::string DemangleTypeName(const char *p) {
        return std::string{p};
    }
} // namespace
#else
#include <cxxabi.h>
namespace {
    std::string DemangleTypeName(const char *p) {
        char *demangled_name_buf = abi::__cxa_demangle(p, nullptr, nullptr, nullptr);
        // Demangling can fail; the mangled spelling is still a usable description then, and
        // constructing from a null pointer would not be.
        std::string name{demangled_name_buf != nullptr ? demangled_name_buf : p};
        std::free(demangled_name_buf);
        return name;
    }
} // namespace
#endif

namespace Engine::Rhi {
    struct StructuredBufferPlacer::impl {
        struct TypeInfo {
            // type info is used for type checking only.
            const std::type_info *info{nullptr};
            /// The portable spelling of the same thing, for a description.
            Kind kind{Kind::Unknown};
            size_t offset{};
            // Size of the variable. If the variable is a buffer,
            // then is the maximal size of the buffer.
            size_t size{};

            const StructuredBufferPlacer *subbuffer{nullptr};
        };

        // TODO: replace `std::string` by a index and a string table for better performance.
        std::unordered_map<std::string, TypeInfo> mapping{};

        struct SizeStatistic {
            bool max_size_dirty{0};
            size_t max_size{0};
        };
        mutable SizeStatistic size;

        // Total block size in the target layout, including trailing padding.
        // 0 means no block size was declared via SetBlockSize.
        size_t declared_block_size{0};
    };

    StructuredBufferPlacer::StructuredBufferPlacer() noexcept : pimpl(std::make_unique<impl>()) {
    }

    StructuredBufferPlacer::~StructuredBufferPlacer() noexcept = default;

    std::vector<StructuredBufferPlacer::Entry> StructuredBufferPlacer::Enumerate() const {
        std::vector<Entry> entries;
        entries.reserve(pimpl->mapping.size());
        for (const auto &[name, info] : pimpl->mapping) {
            if (info.subbuffer != nullptr) {
                for (const Entry &inner : info.subbuffer->Enumerate()) {
                    entries.push_back(Entry{inner.name, info.offset + inner.offset, inner.size, inner.kind});
                }
                continue;
            }
            entries.push_back(Entry{name, info.offset, info.size, info.kind});
        }
        // A map has no order of its own; offsets are what a writer cares about, so the list is in
        // them.
        std::sort(entries.begin(), entries.end(), [](const Entry &lhs, const Entry &rhs) {
            return lhs.offset < rhs.offset;
        });
        return entries;
    }

    void StructuredBufferPlacer::AddVariable(
        const std::string &name, size_t offset, size_t size, const std::type_info *type
    ) {
        pimpl->size.max_size_dirty = true;

        Kind kind = Kind::Unknown;
        if (type != nullptr) {
            if (*type == typeid(float)) {
                kind = Kind::Float;
            } else if (*type == typeid(float[4])) {
                kind = Kind::Float4;
            } else if (*type == typeid(float[16])) {
                kind = Kind::Matrix4;
            } else if (*type == typeid(int32_t)) {
                kind = Kind::Int32;
            } else if (*type == typeid(uint32_t)) {
                kind = Kind::UInt32;
            }
        }
        pimpl->mapping[name] =
            impl::TypeInfo{.info = type, .kind = kind, .offset = offset, .size = size, .subbuffer = nullptr};
    }

    void StructuredBufferPlacer::AddStructuredBuffer(
        const std::string &name, size_t offset, const StructuredBufferPlacer &buffer
    ) {
        pimpl->size.max_size_dirty = true;

        pimpl->mapping[name] =
            impl::TypeInfo{.info = &typeid(StructuredBuffer), .offset = offset, .size = 0, .subbuffer = &buffer};
    }

    size_t StructuredBufferPlacer::GetRequiredSize() const noexcept {
        if (!pimpl->size.max_size_dirty) return pimpl->size.max_size;

        size_t max_size{0};
        for (const auto &[k, v] : pimpl->mapping) {
            size_t element_size{0};
            if (v.info != nullptr && *v.info == typeid(StructuredBuffer)) {
                assert(v.subbuffer);
                element_size = v.subbuffer->GetRequiredSize();
            } else {
                element_size = v.size;
            }
            max_size = std::max(max_size, element_size + v.offset);
        }
        pimpl->size.max_size_dirty = false;
        pimpl->size.max_size = max_size;
        return max_size;
    }

    void StructuredBufferPlacer::SetBlockSize(size_t block_size) noexcept {
        pimpl->declared_block_size = block_size;
    }

    size_t StructuredBufferPlacer::GetBlockSize() const noexcept {
        const size_t required = GetRequiredSize();
        if (pimpl->declared_block_size == 0) return required;

        assert(
            pimpl->declared_block_size >= required
            && "The declared block size must be at least as large as the required size."
        );
        return pimpl->declared_block_size;
    }

    void StructuredBufferPlacer::WriteBuffer(const StructuredBuffer &data, std::byte *buffer) const noexcept {
        for (const auto &[name, info] : pimpl->mapping) {
            auto varptr = data.GetVariable(name);
            if (varptr == nullptr) {
                SDL_LogWarn(
                    SDL_LOG_CATEGORY_APPLICATION,
                    "Cannot find variable of name %s in the given structured buffer.",
                    name.c_str()
                );
                continue;
            }
            if (info.info != nullptr && varptr->type != nullptr && !(*info.info == *varptr->type)) {
                SDL_LogWarn(
                    SDL_LOG_CATEGORY_APPLICATION,
                    "Variable of name %s has type %s in the placer but %s in the buffer.",
                    name.c_str(),
                    DemangleTypeName(info.info->name()).c_str(),
                    DemangleTypeName(varptr->type->name()).c_str()
                );
            }

            if (info.info != nullptr && *info.info == typeid(StructuredBuffer)) {
                // Recursively process buffer writes.
                using cbp = const StructuredBuffer *;
                assert(info.subbuffer != nullptr);
                assert(varptr->value.size() >= sizeof(cbp));
                auto embedded_buffer_ptr = *reinterpret_cast<const cbp *>(varptr->value.data());
                info.subbuffer->WriteBuffer(*embedded_buffer_ptr, buffer + info.offset);
            } else {
                // For other standard-layout variables, just memcpy them.
                assert(varptr->value.size() >= info.size);
                std::memcpy(buffer + info.offset, varptr->value.data(), info.size);
            }
        }
    }
    void StructuredBufferPlacer::WriteBuffer(const StructuredBuffer &data, std::vector<std::byte> &buffer) const {
        buffer.resize(GetRequiredSize());
        WriteBuffer(data, buffer.data());
    }
} // namespace Engine::Rhi

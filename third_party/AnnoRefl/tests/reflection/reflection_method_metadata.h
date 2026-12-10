#ifndef CTEST_REFLECTION_METHOD_METADATA_H
#define CTEST_REFLECTION_METHOD_METADATA_H

#include <AnnoRefl/macros.h>
#include <string>

// A base with reflected methods of its own, so enumeration can be checked for
// inherited entries.
class REFL_SER_CLASS(REFL_WHITELIST) MetadataBase {
    REFL_SER_BODY(MetadataBase)
public:
    MetadataBase() = default;
    virtual ~MetadataBase() = default;

    REFL_ENABLE int GetBaseValue() const;
    REFL_ENABLE void SetBaseValue(int value);
    REFL_ENABLE void Reset();

protected:
    int m_base_value = 7;
};

// Overloads, a const method, a reference parameter and a by-value string return:
// the shape a dynamic caller has to reconstruct from metadata alone.
class REFL_SER_CLASS(REFL_WHITELIST) MetadataDerived : public MetadataBase {
    REFL_SER_BODY_OVERRIDE(MetadataDerived)
public:
    REFL_ENABLE MetadataDerived(int seed);
    virtual ~MetadataDerived() = default;

    REFL_SER_ENABLE int m_seed = 0;

    REFL_ENABLE int Add(int a, int b);
    REFL_ENABLE int Add(int a, int b, int c);
    REFL_ENABLE float Scale(float factor, const std::string &label);
    REFL_ENABLE std::string Describe() const;
    REFL_ENABLE void Mark(const std::string &label);

protected:
    std::string m_label{};
};

inline int MetadataBase::GetBaseValue() const {
    return m_base_value;
}

inline void MetadataBase::SetBaseValue(int value) {
    m_base_value = value;
}

inline void MetadataBase::Reset() {
    m_base_value = 7;
}

inline MetadataDerived::MetadataDerived(int seed) : m_seed(seed) {
}

inline int MetadataDerived::Add(int a, int b) {
    return m_seed + a + b;
}

inline int MetadataDerived::Add(int a, int b, int c) {
    return m_seed + a + b + c;
}

inline float MetadataDerived::Scale(float factor, const std::string &label) {
    return factor * static_cast<float>(m_seed + static_cast<int>(label.size()));
}

inline std::string MetadataDerived::Describe() const {
    return m_label + ":" + std::to_string(m_seed);
}

inline void MetadataDerived::Mark(const std::string &label) {
    m_label = label;
}

void RunReflectionMethodMetadataTest();

#endif // CTEST_REFLECTION_METHOD_METADATA_H

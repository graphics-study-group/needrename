#ifndef ANROREFL_MACROS_INCLUDED
#define ANROREFL_MACROS_INCLUDED

// reflection mode: 'WhiteList', 'BlackList'. Default is 'WhiteList'
// serialization mode: 'DefaultSerialization' for automatic generating function, 'CustomSerializaion' for custom
// serialization. Default is 'DefaultSerialize'
#define REFL_WHITELIST "WhiteList"
#define REFL_BLACKLIST "BlackList"
#define SER_DEFAULT "DefaultSerialization"
#define SER_CUSTOM "CustomSerialization"

// Member contracts are separate from serialization. The first argument
// supplies the reflected name, subsequent arguments are optional metadata.
#define REFL_CLASS(mode) REFL_SER_CLASS(REFL_WHITELIST " " #mode)
#define REFL_PROPERTY(...) ANNO_MEMBER("Field", __VA_ARGS__)
#define REFL_GETTER(...) ANNO_MEMBER("Getter", __VA_ARGS__)
#define REFL_SETTER(...) ANNO_MEMBER("Setter", __VA_ARGS__)
#define REFL_METHOD(...) ANNO_MEMBER("Method", __VA_ARGS__)

#if defined(__clang__)
#define ANNO_MEMBER(kind, ...) [[clang::annotate("%MEMBER " kind " " #__VA_ARGS__)]] REFL_ENABLE
#define REFL_SER_CLASS(...) [[clang::annotate("%REFL_SER_CLASS " __VA_ARGS__)]]
#define REFL_ENABLE [[clang::annotate("%REFLECTION ENABLE")]]
#define REFL_DISABLE [[clang::annotate("%REFLECTION DISABLE")]]
#define SER_ENABLE [[clang::annotate("%SERIALIZATION ENABLE")]]
#define SER_DISABLE [[clang::annotate("%SERIALIZATION DISABLE")]]
#define REFL_SER_ENABLE [[clang::annotate("%REFLECTION ENABLE"), clang::annotate("%SERIALIZATION ENABLE")]]
#define REFL_SER_DISABLE [[clang::annotate("%REFLECTION DISABLE"), clang::annotate("%SERIALIZATION DISABLE")]]
#else
#define ANNO_MEMBER(...)
#define REFL_SER_CLASS(...)
#define REFL_ENABLE
#define REFL_DISABLE
#define SER_ENABLE
#define SER_DISABLE
#define REFL_SER_ENABLE
#define REFL_SER_DISABLE
#endif

/// Serialization body for regular class. Declare some virtual serialization functions and backdoor constructor.
#define REFL_SER_BODY(class_name, ...)                                                                                 \
public:                                                                                                                \
    friend class AnnoRefl::Registrar;                                                                                  \
    REFL_DISABLE virtual void _SERIALIZATION_SAVE_(AnnoRefl::Archive &buffer) const;                                  \
    REFL_DISABLE virtual void _SERIALIZATION_LOAD_(AnnoRefl::Archive &buffer);                                        \
    REFL_ENABLE class_name(AnnoRefl::SerializationMarker marker);

/// Serialization body for regular class. Declare some virtual **override** serialization functions and backdoor constructor.
/// Use this when the base class has these functions to avoid warnings.
#define REFL_SER_BODY_OVERRIDE(class_name, ...)                                                                        \
public:                                                                                                                \
    friend class AnnoRefl::Registrar;                                                                                  \
    REFL_DISABLE virtual void _SERIALIZATION_SAVE_(AnnoRefl::Archive &buffer) const override;                         \
    REFL_DISABLE virtual void _SERIALIZATION_LOAD_(AnnoRefl::Archive &buffer) override;                               \
    REFL_ENABLE class_name(AnnoRefl::SerializationMarker marker);

/// Serialization body for regular class. Declare some non-virtual serialization functions and backdoor constructor.
/// Use this when the class is 'final' to avoid warnings.
#define REFL_SER_BODY_FINAL(class_name, ...)                                                                           \
public:                                                                                                                \
    friend class AnnoRefl::Registrar;                                                                                  \
    REFL_DISABLE void _SERIALIZATION_SAVE_(AnnoRefl::Archive &buffer) const;                                          \
    REFL_DISABLE void _SERIALIZATION_LOAD_(AnnoRefl::Archive &buffer);                                                \
    REFL_ENABLE class_name(AnnoRefl::SerializationMarker marker);

/// Serialization body for simple struct. Declare non-virtual serialization functions. No construtor.
#define REFL_SER_SIMPLE_STRUCT(class_name, ...)                                                                        \
public:                                                                                                                \
    friend class AnnoRefl::Registrar;                                                                                  \
    REFL_DISABLE void _SERIALIZATION_SAVE_(AnnoRefl::Archive &buffer) const;                                          \
    REFL_DISABLE void _SERIALIZATION_LOAD_(AnnoRefl::Archive &buffer);

namespace AnnoRefl {
    class Registrar;
    class Archive;
    struct SerializationMarker;
} // namespace AnnoRefl

#endif // ANROREFL_MACROS_INCLUDED

#pragma once
#include <Script/script_export.h>
#include <cstddef>
#include <string>
namespace Engine {
    struct ContextAccess;
    /** @brief Borrow the current execution frame for a native binding.
     *
     * Indices are local to this invocation. Store persistent objects using references,
     * never by retaining a callback's context or a borrowed data pointer.
     */
    class SCRIPT_API ScriptCallContext {
        friend struct ContextAccess;
        void *m_state;
        explicit ScriptCallContext(void *state) : m_state(state) {
        }

    public:
        using Callback = int (*)(ScriptCallContext *);
        enum class Kind {
            Nil,
            Boolean,
            Number,
            String,
            Vector,
            Other
        };
        bool SameVM(const ScriptCallContext &other) const noexcept;
        Kind Type(int index);
        void PushCallback(Callback callback, const char *name, int captures = 0);
        static int Capture(int slot);
        void *&Host();
        std::string Caller();
        void Traceback(const char *message, int level);
        void Format(const char *format, ...);
        [[noreturn]] void Fail(const char *format, ...);
        void *Allocate(size_t size, void (*destroy)(void *));
        int Top();
        void Restore(int a);
        bool IsNil(int a);
        bool IsNumber(int a);
        bool IsBoolean(int a);
        bool IsTable(int a);
        bool IsVector(int a);
        bool IsString(int a);
        bool IsFunction(int a);
        bool Boolean(int a);
        double Number(int a);
        const char *String(int a);
        const char *Bytes(int a, size_t *b);
        const float *Vector(int a);
        void *Data(int a);
        void PushBoolean(bool a);
        void PushNumber(double a);
        void PushString(const char *a);
        void PushBytes(const char *a, size_t b);
        void PushVector(float a, float b, float c);
        void PushNil();
        void Copy(int a);
        void Insert(int a);
        void Remove(int a);
        void Pop(int a);
        bool Next(int a);
        void ReadIndex(int a, int b);
        void WriteIndex(int a, int b);
        bool Same(int a, int b);
        int Length(int a);
        void PushReference(int a);
        int Reference(int a);
        void Release(int a);
        void ReadField(int a, const char *b);
        void WriteField(int a, const char *b);
        void DefineGlobal(const char *a);
        void ReadKey(int a);
        void SetMetatable(int a);
        void NewTable();
        void CreateTable(int a, int b);
        int ProtectedCall(int a, int b, int c);
        double RequireNumber(int a);
        const char *RequireString(int a);
        double OptionalNumber(int a, double b);
    };
} // namespace Engine

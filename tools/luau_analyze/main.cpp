// luau-analyze: the engine's Luau analyzer.
//
// It type-checks Luau sources and, unlike upstream's CLI, it can load the engine's
// declarations first. The engine's declarations are definition files
// (`declare extern type ...`), and definition syntax is only enabled when a source
// is loaded *as* a definition: upstream's `luau-analyze` has no way to do that, so
// it cannot check a script against them. This tool is the engine's own: every
// `.d.luau` argument is registered as a definition before the remaining scripts are
// checked, the same order a language server uses.
//
// Declaration files are processed in the order they are given, and a definition's
// `extends` clause needs its base class declared first, so callers pass them in
// dependency order (engine modules first, then the project's own).
//
// Usage: luau-analyze [--mode=strict|nonstrict] <file.d.luau | file.luau> ...
//
// Exit code: 0 when nothing was reported, 1 when any file failed to parse or check.

#include "Luau/AnalyzeRequirer.h"
#include "Luau/BuiltinDefinitions.h"
#include "Luau/Config.h"
#include "Luau/FileUtils.h"
#include "Luau/Frontend.h"
#include "Luau/StringUtils.h"
#include "Luau/TypeCheckLimits.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {
    constexpr const char *DEFINITION_SUFFIX = ".d.luau";

    bool IsDefinitionFile(const std::string &path) {
        const size_t suffix_length = std::strlen(DEFINITION_SUFFIX);
        return path.size() > suffix_length
               && path.compare(path.size() - suffix_length, suffix_length, DEFINITION_SUFFIX) == 0;
    }

    struct EngineFileResolver final : Luau::FileResolver {
        std::optional<Luau::SourceCode> readSource(const Luau::ModuleName &name) override {
            std::optional<std::string> source = readFile(name);
            if (!source) {
                return std::nullopt;
            }
            // Declarations are loaded as definitions, never as checked modules.
            return Luau::SourceCode{*source, Luau::SourceCode::Module};
        }

        std::optional<Luau::ModuleInfo> resolveModule(
            const Luau::ModuleInfo *context, Luau::AstExpr *node, const Luau::TypeCheckLimits &
        ) override {
            Luau::AstExprConstantString *expr = node->as<Luau::AstExprConstantString>();
            if (expr == nullptr) {
                return std::nullopt;
            }
            std::string path{expr->value.data, expr->value.size};

            FileNavigationContext navigation{context->name};
            Luau::Require::ErrorHandler nullErrorHandler{};
            Luau::Require::Navigator navigator(navigation, nullErrorHandler);
            if (navigator.navigate(std::move(path)) != Luau::Require::Navigator::Status::Success) {
                return std::nullopt;
            }
            if (!navigation.isModulePresent()) {
                return std::nullopt;
            }
            if (std::optional<std::string> identifier = navigation.getIdentifier()) {
                return Luau::ModuleInfo{*identifier};
            }
            return std::nullopt;
        }

        std::string getHumanReadableModuleName(const Luau::ModuleName &name) const override {
            return name;
        }
    };

    // The engine's declaration and script files carry their own `--!strict` /
    // `--!nonstrict` pragmas, so one default mode for the whole run is enough.
    // `.luaurc` alias files are not read: engine scripts resolve requires through
    // the runtime, not through editor configuration.
    struct EngineConfigResolver final : Luau::ConfigResolver {
        explicit EngineConfigResolver(Luau::Mode mode) {
            config.mode = mode;
        }

        const Luau::Config &getConfig(const Luau::ModuleName &, const Luau::TypeCheckLimits &) const override {
            return config;
        }

        Luau::Config config;
    };

    void Report(const char *name, const Luau::Location &location, const char *type, const std::string &message) {
        std::fprintf(
            stderr,
            "%s(%d,%d): %s: %s\n",
            name,
            location.begin.line + 1,
            location.begin.column + 1,
            type,
            message.c_str()
        );
    }

    bool ReportErrors(Luau::Frontend &frontend, const std::string &name) {
        std::optional<Luau::CheckResult> result = frontend.getCheckResult(name, false);
        if (!result) {
            std::fprintf(stderr, "%s: no check result\n", name.c_str());
            return false;
        }

        for (const Luau::TypeError &error : result->errors) {
            if (const Luau::SyntaxError *syntax_error = Luau::get_if<Luau::SyntaxError>(&error.data)) {
                Report(name.c_str(), error.location, "SyntaxError", syntax_error->message);
            } else {
                Report(
                    name.c_str(), error.location, "TypeError", Luau::toString(error, Luau::TypeErrorToStringOptions{})
                );
            }
        }
        for (const Luau::LintWarning &warning : result->lintResult.errors) {
            Report(name.c_str(), warning.location, Luau::LintWarning::getName(warning.code), warning.text);
        }
        return result->errors.empty() && result->lintResult.errors.empty();
    }

    // Register one declaration file, reporting why it was rejected when it is.
    bool LoadDefinition(Luau::Frontend &frontend, const std::string &path) {
        std::optional<std::string> source = readFile(path);
        if (!source) {
            std::fprintf(stderr, "%s: cannot read declaration file\n", path.c_str());
            return false;
        }

        Luau::LoadDefinitionFileResult result = frontend.loadDefinitionFile(
            frontend.globals,
            frontend.globals.globalScope,
            std::string_view{*source},
            path,
            /* captureComments */ false
        );
        if (result.success) {
            return true;
        }

        for (const Luau::ParseError &error : result.parseResult.errors) {
            Report(path.c_str(), error.getLocation(), "SyntaxError", error.getMessage());
        }
        if (result.module) {
            for (const Luau::TypeError &error : result.module->errors) {
                Report(
                    path.c_str(), error.location, "TypeError", Luau::toString(error, Luau::TypeErrorToStringOptions{})
                );
            }
        }
        return false;
    }
} // namespace

int main(int argc, char **argv) {
    Luau::Mode mode = Luau::Mode::Nonstrict;
    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "--help") == 0) {
            std::printf("Usage: %s [--mode=strict|nonstrict] <file.d.luau | file.luau> ...\n", argv[0]);
            std::printf("\nEach .d.luau argument is loaded as a declaration file before the scripts are checked;\n");
            std::printf("pass them in dependency order (a declaration's base class must come first).\n");
            return 0;
        }
        if (std::strcmp(argv[i], "--mode=strict") == 0) {
            mode = Luau::Mode::Strict;
        } else if (std::strcmp(argv[i], "--mode=nonstrict") == 0) {
            mode = Luau::Mode::Nonstrict;
        } else if (argv[i][0] == '-' && argv[i][1] != '\0') {
            std::fprintf(stderr, "Error: unrecognized option '%s'.\n", argv[i]);
            return 1;
        }
    }

    std::vector<std::string> files = getSourceFiles(argc, argv);
    if (files.empty()) {
        std::fprintf(stderr, "Error: no input files.\n");
        return 1;
    }

    EngineFileResolver file_resolver;
    EngineConfigResolver config_resolver{mode};
    Luau::FrontendOptions frontend_options;
    frontend_options.runLintChecks = true;

    Luau::Frontend frontend{Luau::SolverMode::New, &file_resolver, &config_resolver, frontend_options};
    Luau::registerBuiltinGlobals(frontend, frontend.globals);

    bool ok = true;
    std::vector<std::string> scripts;
    for (const std::string &path : files) {
        if (IsDefinitionFile(path)) {
            ok = LoadDefinition(frontend, path) && ok;
        } else {
            scripts.push_back(path);
        }
    }

    for (const std::string &path : scripts) {
        frontend.queueModuleCheck(path);
    }

    std::vector<Luau::ModuleName> checked =
        frontend.checkQueuedModules(std::nullopt, [](std::vector<std::function<void()>> tasks) {
            for (std::function<void()> &task : tasks) {
                task();
            }
        });

    for (const std::string &path : scripts) {
        if (std::find(checked.begin(), checked.end(), path) == checked.end()) {
            std::fprintf(stderr, "%s: cannot check this file\n", path.c_str());
            ok = false;
            continue;
        }
        ok = ReportErrors(frontend, path) && ok;
    }

    return ok ? 0 : 1;
}

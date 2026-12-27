"""Emit host bindings and strict declarations from one reflection traversal."""
from pathlib import Path
import re


def script_type(native):
    name = re.sub(r"\b(const|class|struct)\b|&", "", native).strip()
    if name in ("float", "double", "int", "unsigned int"):
        return "number"
    if name in ("std::string", "string") or "basic_string<char" in name:
        return "string"
    if name == "glm::vec3" or "glm::vec<3," in name:
        return "vector"
    if name in ("Engine::Transform", "Transform"):
        return "Engine_Transform"
    if name in ("Engine::ObjectHandle", "ObjectHandle"):
        return "Engine_GameObject?"
    if name == "bool":
        return "boolean"
    if name == "void":
        return "()"
    raise ValueError(f"No script mapping for {native}")


def generate(parser, config):
    root = Path(config["generated_temp_dir"])
    module = config["target_name"]
    native = ["// Generated binding contributions. Included only by the host."]
    declarations = ["-- Generated from explicit reflection contracts."]
    for owner, model in sorted(parser.types.items()):
        if "Script" not in model.metadata:
            continue
        declarations.append("declare extern type " + owner.replace("::", "_") + " with")
        for key, prop in model.properties.items():
            if "NoScript" in prop["tags"]:
                continue
            ty = script_type(prop["type"])
            getter = prop["Getter"] or prop["Field"]
            setter = prop["Setter"] or prop["Field"]
            if prop["description"]:
                declarations.append("    -- " + " ".join(prop["description"].splitlines()))
            prefix = "" if setter else "read "
            declarations.append(f"    {prefix}{key}: {ty}")
            write = f"&{owner}::{setter}" if setter else "nullptr"
            native.append(f'registry.Property<{owner}, &{owner}::{getter}, {write}>("{owner}", "{key}");')
        for key, (method, tags, description) in model.named_methods.items():
            if "NoScript" in tags:
                continue
            args = "".join(f", arg{i}: {script_type(arg.full_name)}" for i, arg in enumerate(method.arg_types))
            ret = script_type(method.return_type.full_name)
            declarations.append(f"    function {key}(self{args}): {ret}")
            native.append(f'registry.Method("{owner}", "{method.name}", "{key}");')
        declarations.append("end")
    for suffix, lines in ((".script.inc", native), (".d.luau", declarations)):
        (root / (module + suffix)).write_text("\n".join(lines) + "\n", encoding="utf8")

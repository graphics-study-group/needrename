"""Generate Luau declarations from reflected C++ types."""

import re

OPAQUE_PLACEHOLDER = "any"

EXACT_TYPE_MAPPINGS = {
    "void": "()",
    # Scalars.
    "bool": "boolean",
    "char": "number",
    "signed char": "number",
    "unsigned char": "number",
    "char8_t": "number",
    "char16_t": "number",
    "char32_t": "number",
    "wchar_t": "number",
    "short": "number",
    "short int": "number",
    "unsigned short": "number",
    "unsigned short int": "number",
    "int": "number",
    "signed": "number",
    "signed int": "number",
    "unsigned": "number",
    "unsigned int": "number",
    "long": "number",
    "long int": "number",
    "unsigned long": "number",
    "unsigned long int": "number",
    "long long": "number",
    "long long int": "number",
    "unsigned long long": "number",
    "unsigned long long int": "number",
    "float": "number",
    "double": "number",
    "long double": "number",
    "std::size_t": "number",
    "size_t": "number",
    "ptrdiff_t": "number",
    "std::ptrdiff_t": "number",
    "int8_t": "number",
    "int16_t": "number",
    "int32_t": "number",
    "int64_t": "number",
    "uint8_t": "number",
    "uint16_t": "number",
    "uint32_t": "number",
    "uint64_t": "number",
    "intptr_t": "number",
    "uintptr_t": "number",
    "std::int8_t": "number",
    "std::int16_t": "number",
    "std::int32_t": "number",
    "std::int64_t": "number",
    "std::uint8_t": "number",
    "std::uint16_t": "number",
    "std::uint32_t": "number",
    "std::uint64_t": "number",
    "std::intptr_t": "number",
    "std::uintptr_t": "number",
    # Strings.
    "std::string": "string",
    "std::string_view": "string",
    "char *": "string",
    "unsigned char *": "string",
    # GLM vectors map to native Luau vectors.
    "glm::vec2": "vector",
    "glm::vec3": "vector",
    "glm::vec4": "vector",
    # Matrix and quaternion values use the opaque type.
    "glm::mat3": OPAQUE_PLACEHOLDER,
    "glm::mat4": OPAQUE_PLACEHOLDER,
    "glm::quat": OPAQUE_PLACEHOLDER,
}

# Container spellings include the libc++ inline namespace.
_PREFIX_POINTERS = ("std::shared_ptr", "std::unique_ptr", "std::weak_ptr")
_PREFIX_ARRAYS = ("std::vector", "std::array", "std::span")
_PREFIX_POINTERS += tuple(name.replace("std::", "std::__1::") for name in _PREFIX_POINTERS)
_PREFIX_ARRAYS += tuple(name.replace("std::", "std::__1::") for name in _PREFIX_ARRAYS)

_LUAU_KEYWORDS = {
    "and", "break", "do", "else", "elseif", "end", "false", "for", "function", "if",
    "in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until",
    "while", "continue", "type", "declare", "export",
}


def luau_identifier(type_name: str) -> str:
    """Convert a qualified C++ name to a Luau identifier."""
    identifier = re.sub(r"[<>,: *&\[\]()]", "_", type_name)
    identifier = re.sub(r"_+", "_", identifier).strip("_")
    if not identifier:
        identifier = "Anonymous"
    if identifier[0].isdigit():
        identifier = "T_" + identifier
    if identifier in _LUAU_KEYWORDS:
        identifier += "_"
    return identifier


def split_template_instance(type_name: str):
    """Split `std::vector<X, Y>` into (`std::vector`, [`X`, `Y`]) at bracket depth 1."""
    start = type_name.find("<")
    if start < 0 or not type_name.endswith(">"):
        return None, []
    base = type_name[:start].strip()
    inner = type_name[start + 1 : -1]
    arguments = []
    depth = 0
    current = ""
    for character in inner:
        if character == "<":
            depth += 1
        elif character == ">":
            depth -= 1
        if character == "," and depth == 0:
            arguments.append(current.strip())
            current = ""
        else:
            current += character
    if current.strip():
        arguments.append(current.strip())
    return base, arguments


class EnumDeclaration:
    def __init__(self, enum_type):
        self.name = luau_identifier(enum_type.full_name)
        self.cpp_name = enum_type.full_name
        self.values = list(enum_type.values)


class FieldDeclaration:
    def __init__(self, name, luau_type):
        self.name = name
        self.type = luau_type


class MethodOverload:
    """One mapped overload: Luau types of its parameters, and its return type."""

    def __init__(self, parameter_types, return_type):
        self.parameter_types = parameter_types
        self.return_type = return_type


class MethodDeclaration:
    def __init__(self, name, overloads):
        self.name = name
        self.overloads = overloads


class ClassDeclaration:
    def __init__(self, type_name, class_identifier):
        self.cpp_name = type_name.full_name
        self.name = class_identifier
        self.base = None
        self.fields = []
        self.methods = []


class DeclarationModule:
    """The declarations of one parser run, ready for the template."""

    def __init__(self, parser):
        self.parser = parser
        self.unmapped_types = {}
        self.enums = []
        self.classes = []
        self._build()

    def _record_unmapped(self, cpp_name, site):
        self.unmapped_types.setdefault(cpp_name, set()).add(site)

    def map_type(self, cpp_type, site):
        """Map a parser Type to a Luau type expression."""
        return self.map_type_name(cpp_type.full_name, site)

    def map_type_name(self, cpp_name, site):
        name = cpp_name.strip()

        # Exact mappings take precedence over pointer and container rules.
        if name in EXACT_TYPE_MAPPINGS:
            mapped = EXACT_TYPE_MAPPINGS[name]
            if mapped == OPAQUE_PLACEHOLDER:
                self._record_unmapped(name, site)
            return mapped

        if name.startswith("const "):
            return self.map_type_name(name[len("const ") :], site)
        if name.endswith("&&"):
            return self.map_type_name(name[:-2].strip(), site)
        if name.endswith("&"):
            return self.map_type_name(name[:-1].strip(), site)
        if name.endswith("*"):
            return self.map_type_name(name[:-1].strip(), site) + "?"

        base, arguments = split_template_instance(name)
        if base in _PREFIX_POINTERS and arguments:
            return self.map_type_name(arguments[0], site) + "?"
        if base in _PREFIX_ARRAYS and arguments:
            return "{%s}" % self.map_type_name(arguments[0], site)
        if base is not None:
            self._record_unmapped(name, site)
            return OPAQUE_PLACEHOLDER

        if name in self.parser.types or name in self.parser.enums or name in self.parser.type_file_map:
            return luau_identifier(name)

        self._record_unmapped(name, site)
        return OPAQUE_PLACEHOLDER

    def map_field(self, field, site):
        if field.array_type is not None:
            return "{%s}" % self.map_type_name(field.element_type_full_name, site)
        return self.map_type(field.type, site)

    def _is_declared_type(self, full_name):
        """Whether a declaration for this C++ type exists (here or in a parent)."""
        return (
            full_name in self.parser.types
            or full_name in self.parser.enums
            or full_name in self.parser.type_file_map
        )

    def _declared_base(self, type_name):
        """Select the first reflected base for Luau single inheritance."""
        for base_type in type_name.base_types:
            if self._is_declared_type(base_type.full_name):
                return luau_identifier(base_type.full_name)
        return None

    def _ordered_type_names(self):
        """Sort the run's types so every base class precedes its derived classes."""
        ordered = []
        visited = set()
        visiting = set()

        def visit(full_name):
            if full_name in visited or full_name in visiting:
                return
            visiting.add(full_name)
            for base_type in self.parser.types[full_name].base_types:
                if base_type.full_name in self.parser.types:
                    visit(base_type.full_name)
            visiting.discard(full_name)
            visited.add(full_name)
            ordered.append(full_name)

        for full_name in sorted(self.parser.types):
            visit(full_name)
        return ordered

    def _build(self):
        for full_name in sorted(self.parser.enums):
            self.enums.append(EnumDeclaration(self.parser.enums[full_name]))

        for full_name in self._ordered_type_names():
            type_name = self.parser.types[full_name]
            class_identifier = luau_identifier(full_name)
            declaration = ClassDeclaration(type_name, class_identifier)
            declaration.base = self._declared_base(type_name)

            for field in type_name.fields:
                site = "%s.%s" % (full_name, field.name)
                declaration.fields.append(FieldDeclaration(field.name, self.map_field(field, site)))

            grouped = {}
            for method in type_name.methods:
                grouped.setdefault(method.name, []).append(method)
            for method_name in sorted(grouped):
                site = "%s.%s" % (full_name, method_name)
                overloads = []
                for overload in grouped[method_name]:
                    parameter_types = [
                        self.map_type(argument_type, site) for argument_type in overload.arg_types
                    ]
                    return_type = self.map_type(overload.return_type, site)
                    if overload.return_type.full_name == "void":
                        return_type = None
                    overloads.append(MethodOverload(parameter_types, return_type))
                declaration.methods.append(MethodDeclaration(method_name, overloads))

            self.classes.append(declaration)

    def enum_type_expression(self, enum_declaration):
        if not enum_declaration.values:
            return "string"
        return " | ".join('"%s"' % value for value in enum_declaration.values)

    def unmapped_comment_lines(self):
        lines = []
        for cpp_name in sorted(self.unmapped_types):
            sites = ", ".join(sorted(self.unmapped_types[cpp_name]))
            lines.append("--   %s (used by %s)" % (cpp_name, sites))
        return lines

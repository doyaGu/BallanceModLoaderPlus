#!/usr/bin/env python3
"""Generate deterministic typed IMC bindings from compact .imc interfaces.

The loader never reads .imc or .imc.lock files at runtime. Authors edit the
small declaration-oriented .imc file; this tool owns the adjacent .imc.lock
snapshot that assigns permanent wire identities and records compatibility.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Any


SUPPORTED_FIELD_TYPES = frozenset({
    "bool", "int", "float", "int64", "uint64", "double", "string", "bytes",
    "object", "vec2", "vec3", "mat4",
    "array<bool>", "array<int>", "array<float>", "array<int64>",
    "array<uint64>", "array<double>", "array<string>", "array<object>",
    "array<vec2>", "array<vec3>", "array<mat4>",
})

ENUM_UNDERLYING_RANGES = {
    "int": (-(1 << 31), (1 << 31) - 1),
    "int64": (-(1 << 63), (1 << 63) - 1),
    "uint64": (0, (1 << 64) - 1),
}

KEY_RE = re.compile(r"^[A-Za-z0-9_.-]+$")
KEY_ALNUM_RE = re.compile(r"[A-Za-z0-9]")
API_ID_RE = re.compile(r"^[a-z0-9]+(?:\.[a-z0-9]+)*$")
ENUM_FIELD_RE = re.compile(r"^enum<([A-Za-z0-9_.-]+)>$")


class ApiDefinitionError(ValueError):
    pass


@dataclass(frozen=True)
class IdlToken:
    value: str
    line: int
    column: int


def tokenize_imc(text: str) -> list[IdlToken]:
    """Tokenize the deliberately small, dependency-free .imc language."""
    tokens: list[IdlToken] = []
    index = 0
    line = 1
    column = 1
    length = len(text)

    def advance() -> str:
        nonlocal index, line, column
        character = text[index]
        index += 1
        if character == "\n":
            line += 1
            column = 1
        else:
            column += 1
        return character

    while index < length:
        character = text[index]
        if character.isspace() or (index == 0 and character == "\ufeff"):
            advance()
            continue
        if character == "#" or text.startswith("//", index):
            while index < length and text[index] != "\n":
                advance()
            continue

        token_line, token_column = line, column
        if text.startswith("->", index):
            advance()
            advance()
            tokens.append(IdlToken("->", token_line, token_column))
            continue
        if character in "{}():=,;":
            tokens.append(IdlToken(advance(), token_line, token_column))
            continue

        start = index
        while index < length:
            character = text[index]
            if (character.isspace() or character in "{}():=,;#"
                    or text.startswith("//", index) or text.startswith("->", index)):
                break
            advance()
        if start == index:
            raise ApiDefinitionError(
                f"line {line} column {column}: unexpected character {text[index]!r}"
            )
        tokens.append(IdlToken(text[start:index], token_line, token_column))

    tokens.append(IdlToken("<eof>", line, column))
    return tokens


def key(value: Any, what: str) -> str:
    if not isinstance(value, str) or not KEY_RE.fullmatch(value):
        raise ApiDefinitionError(f"{what} must match {KEY_RE.pattern}")
    if not KEY_ALNUM_RE.search(value):
        raise ApiDefinitionError(f"{what} must contain at least one ASCII letter or digit")
    return value


def api_key(value: Any, what: str) -> str:
    if not isinstance(value, str) or not API_ID_RE.fullmatch(value):
        raise ApiDefinitionError(
            f"{what} must use non-empty dot-separated segments containing only "
            "lowercase ASCII letters and digits"
        )
    return value


def reject_unknown_properties(value: dict[str, Any], allowed: tuple[str, ...],
                              what: str) -> None:
    unknown = sorted(set(value).difference(allowed))
    if not unknown:
        return
    label = "property" if len(unknown) == 1 else "properties"
    names = ", ".join(repr(name) for name in unknown)
    expected = ", ".join(allowed)
    raise ApiDefinitionError(
        f"{what} has unknown {label}: {names}; allowed properties: {expected}"
    )


def positive(value: Any, what: str, *, allow_zero: bool = False) -> int:
    if not isinstance(value, int) or isinstance(value, bool) or value < (0 if allow_zero else 1):
        comparison = "non-negative" if allow_zero else "positive"
        raise ApiDefinitionError(f"{what} must be a {comparison} integer")
    return value


def uint32(value: Any, what: str, *, allow_zero: bool = False) -> int:
    result = positive(value, what, allow_zero=allow_zero)
    if result > 0xFFFFFFFF:
        raise ApiDefinitionError(f"{what} must fit in uint32")
    return result


def ranged_integer(value: Any, what: str, minimum: int, maximum: int) -> int:
    if not isinstance(value, int) or isinstance(value, bool) or not minimum <= value <= maximum:
        raise ApiDefinitionError(f"{what} must be an integer in [{minimum}, {maximum}]")
    return value


def enum_field_name(field_type: Any) -> str | None:
    if not isinstance(field_type, str):
        return None
    match = ENUM_FIELD_RE.fullmatch(field_type)
    return match.group(1) if match else None


def camel(value: str) -> str:
    parts = [part for part in re.split(r"[_\W]+", value) if part]
    result = "".join(part[:1].upper() + part[1:] for part in parts) or "ApiDefinition"
    if result[0].isdigit():
        result = "_" + result
    return result


def validate_generated_identifiers(enums: list[EnumDefinition], schemas: list[Record],
                                   endpoints: list[Endpoint]) -> None:
    imc_top_level: dict[str, str] = {
        name: "generated IMC helper"
        for name in ("ApiId", "Major", "Minor", "Client", "Provider", "Handlers")
    }

    def add(symbols: dict[str, str], symbol: str, source: str) -> None:
        previous = symbols.get(symbol)
        if previous is not None:
            raise ApiDefinitionError(
                f"generated identifier collision for {symbol}: {previous} and {source}"
            )
        symbols[symbol] = source

    for enum in enums:
        enum_name = camel(enum.name)
        source = f"enum {enum.name}"
        add(imc_top_level, enum_name, source)
        add(imc_top_level, f"IsKnown{enum_name}", source)
        members: dict[str, str] = {}
        for enum_value in enum.values:
            add(members, camel(enum_value.name), f"enum value {enum.name}.{enum_value.name}")

    for record in schemas:
        record_name = camel(record.name)
        source = f"record {record.name}"
        imc_names = [
            f"{record_name}Field",
            f"{record_name}Fields",
            f"{record_name}Payload",
            f"Encoded{record_name}Size",
            f"Encode{record_name}",
            f"Decode{record_name}",
            value_name(record),
        ]
        for generated_name in imc_names:
            add(imc_top_level, generated_name, source)

        members: dict[str, str] = {}
        for field in record.fields:
            member = camel(field.name)
            add(members, member, f"field {record.name}.{field.name}")
            if field.optional:
                add(members, f"Has{member}", f"optional flag for {record.name}.{field.name}")

    imc_client_symbols: dict[str, str] = {}
    provider_handler_symbols: dict[str, str] = {
        name: "generated Provider handler table"
        for name in ("Handlers", "Userdata", "Execution")
    }
    for endpoint in endpoints:
        endpoint_name = camel(endpoint.name)
        source = f"endpoint {endpoint.name}"
        add(imc_top_level, f"{endpoint_name}Route", source)
        if endpoint.kind == "topic":
            add(imc_top_level, f"{endpoint_name}Subscription", source)
            add(imc_top_level, f"{endpoint_name}Callback", source)
            add(imc_top_level, f"_{endpoint_name}Subscription", source)
            add(imc_top_level, f"Subscribe{endpoint_name}", source)
            add(imc_top_level, f"Publish{endpoint_name}", source)
            add(imc_top_level, f"Get{endpoint_name}SubscriberCount", source)
            add(imc_client_symbols, f"Publish{endpoint_name}", source)
            add(imc_client_symbols, f"Subscribe{endpoint_name}", source)
            add(imc_client_symbols, f"Get{endpoint_name}SubscriberCount", source)
        else:
            add(imc_top_level, f"{endpoint_name}Callback", source)
            add(imc_top_level, f"_{endpoint_name}Completion", source)
            add(imc_top_level, f"Is{endpoint_name}Available", source)
            add(imc_top_level, f"BeginCall{endpoint_name}", source)
            add(imc_top_level, f"{endpoint_name}Handler", source)
            add(imc_top_level, f"_{endpoint_name}ProviderDispatch", source)
            add(imc_client_symbols, f"Call{endpoint_name}", source)
            add(imc_client_symbols, f"BeginCall{endpoint_name}", source)
        if endpoint.kind == "rpc":
            add(imc_client_symbols, f"Is{endpoint_name}Available", source)
            add(provider_handler_symbols, endpoint_name, source)


@dataclass(frozen=True)
class EnumValue:
    name: str
    value: int


@dataclass(frozen=True)
class EnumDefinition:
    name: str
    underlying: str
    values: tuple[EnumValue, ...]


@dataclass(frozen=True)
class Field:
    id: int
    name: str
    type: str
    optional: bool


@dataclass(frozen=True)
class Record:
    id: int
    name: str
    fields: tuple[Field, ...]


@dataclass(frozen=True)
class Endpoint:
    name: str
    kind: str
    input_schema: int
    output_schema: int


@dataclass(frozen=True)
class ApiDefinition:
    api_id: str
    major: int
    minor: int
    enums: tuple[EnumDefinition, ...]
    schemas: tuple[Record, ...]
    endpoints: tuple[Endpoint, ...]


def parse_api_definition(raw: Any) -> ApiDefinition:
    if not isinstance(raw, dict):
        raise ApiDefinitionError("top-level value must be an object")
    reject_unknown_properties(
        raw,
        ("api", "version", "enums", "schemas", "rpcs", "topics"),
        "top-level object",
    )
    api_id = api_key(raw.get("api"), "api")
    version = raw.get("version")
    if not isinstance(version, dict):
        raise ApiDefinitionError("version must be an object")
    reject_unknown_properties(version, ("major", "minor"), "version")
    major = uint32(version.get("major"), "version.major")
    minor = uint32(version.get("minor", 0), "version.minor", allow_zero=True)

    raw_enums = raw.get("enums", [])
    if not isinstance(raw_enums, list):
        raise ApiDefinitionError("enums must be an array when present")
    enums: list[EnumDefinition] = []
    enum_names: set[str] = set()
    for index, raw_enum in enumerate(raw_enums):
        if not isinstance(raw_enum, dict):
            raise ApiDefinitionError(f"enums[{index}] must be an object")
        reject_unknown_properties(
            raw_enum, ("name", "underlying", "values"), f"enums[{index}]"
        )
        enum_name = key(raw_enum.get("name"), f"enums[{index}].name")
        if enum_name in enum_names:
            raise ApiDefinitionError(f"duplicate enum name: {enum_name}")
        underlying = raw_enum.get("underlying", "int")
        if underlying not in ENUM_UNDERLYING_RANGES:
            supported = ", ".join(ENUM_UNDERLYING_RANGES)
            raise ApiDefinitionError(
                f"enums[{index}].underlying must be one of {supported}"
            )
        raw_values = raw_enum.get("values")
        if not isinstance(raw_values, list) or not raw_values:
            raise ApiDefinitionError(f"enums[{index}].values must be a non-empty array")
        minimum, maximum = ENUM_UNDERLYING_RANGES[underlying]
        values: list[EnumValue] = []
        value_names: set[str] = set()
        numeric_values: set[int] = set()
        for value_index, raw_value in enumerate(raw_values):
            if not isinstance(raw_value, dict):
                raise ApiDefinitionError(f"enums[{index}].values[{value_index}] must be an object")
            reject_unknown_properties(
                raw_value, ("name", "value"),
                f"enums[{index}].values[{value_index}]",
            )
            value_name = key(raw_value.get("name"), f"enums[{index}].values[{value_index}].name")
            value = ranged_integer(
                raw_value.get("value"), f"enums[{index}].values[{value_index}].value",
                minimum, maximum,
            )
            if value_name in value_names:
                raise ApiDefinitionError(f"duplicate enum value name in {enum_name}: {value_name}")
            if value in numeric_values:
                raise ApiDefinitionError(f"duplicate enum numeric value in {enum_name}: {value}")
            value_names.add(value_name)
            numeric_values.add(value)
            values.append(EnumValue(value_name, value))
        enum_names.add(enum_name)
        enums.append(EnumDefinition(
            enum_name, underlying, tuple(sorted(values, key=lambda item: (item.value, item.name)))
        ))

    raw_schemas = raw.get("schemas", [])
    if not isinstance(raw_schemas, list):
        raise ApiDefinitionError("schemas must be an array")
    schemas: list[Record] = []
    record_ids: set[int] = set()
    record_names: set[str] = set()
    for index, raw_record in enumerate(raw_schemas):
        if not isinstance(raw_record, dict):
            raise ApiDefinitionError(f"schemas[{index}] must be an object")
        reject_unknown_properties(raw_record, ("id", "name", "fields"), f"schemas[{index}]")
        record_id = uint32(raw_record.get("id"), f"schemas[{index}].id")
        record_name = key(raw_record.get("name"), f"schemas[{index}].name")
        if record_id in record_ids or record_name in record_names:
            raise ApiDefinitionError(f"duplicate record id or name: {record_name}")
        raw_fields = raw_record.get("fields", [])
        if not isinstance(raw_fields, list):
            raise ApiDefinitionError(f"schemas[{index}].fields must be an array")
        if len(raw_fields) > 64:
            raise ApiDefinitionError(
                f"schema {record_name} has {len(raw_fields)} fields; IMC schemas support at most 64 fields"
            )
        fields: list[Field] = []
        field_ids: set[int] = set()
        field_names: set[str] = set()
        for field_index, raw_field in enumerate(raw_fields):
            if not isinstance(raw_field, dict):
                raise ApiDefinitionError(f"schemas[{index}].fields[{field_index}] must be an object")
            reject_unknown_properties(
                raw_field, ("id", "name", "type", "optional"),
                f"schemas[{index}].fields[{field_index}]",
            )
            field_id = uint32(raw_field.get("id"), f"schemas[{index}].fields[{field_index}].id")
            field_name = key(raw_field.get("name"), f"schemas[{index}].fields[{field_index}].name")
            field_type = raw_field.get("type")
            enum_name = enum_field_name(field_type)
            if field_type not in SUPPORTED_FIELD_TYPES and enum_name is None:
                raise ApiDefinitionError(f"unsupported field type {field_type!r} in {record_name}.{field_name}")
            if enum_name is not None and enum_name not in enum_names:
                raise ApiDefinitionError(
                    f"field {record_name}.{field_name} references unknown enum {enum_name!r}"
                )
            optional = raw_field.get("optional", False)
            if not isinstance(optional, bool):
                raise ApiDefinitionError(f"{record_name}.{field_name}.optional must be boolean")
            if field_id in field_ids or field_name in field_names:
                raise ApiDefinitionError(f"duplicate field id or name in {record_name}: {field_name}")
            field_ids.add(field_id)
            field_names.add(field_name)
            fields.append(Field(field_id, field_name, field_type, optional))
        record_ids.add(record_id)
        record_names.add(record_name)
        schemas.append(Record(record_id, record_name, tuple(sorted(fields, key=lambda item: item.id))))

    known_schema_ids = {record.id for record in schemas}
    endpoints: list[Endpoint] = []
    endpoint_names: set[str] = set()

    def add_endpoint(endpoint_name: str, kind: str, input_schema: int,
                     output_schema: int) -> None:
        if input_schema and input_schema not in known_schema_ids:
            raise ApiDefinitionError(f"endpoint {endpoint_name} references unknown input schema {input_schema}")
        if output_schema and output_schema not in known_schema_ids:
            raise ApiDefinitionError(f"endpoint {endpoint_name} references unknown output schema {output_schema}")
        if endpoint_name in endpoint_names:
            raise ApiDefinitionError(f"duplicate endpoint name {endpoint_name}")
        endpoint_names.add(endpoint_name)
        endpoints.append(Endpoint(endpoint_name, kind, input_schema, output_schema))

    raw_rpcs = raw.get("rpcs", [])
    raw_topics = raw.get("topics", [])
    if not isinstance(raw_rpcs, list):
        raise ApiDefinitionError("rpcs must be an array when present")
    if not isinstance(raw_topics, list):
        raise ApiDefinitionError("topics must be an array when present")
    if not raw_rpcs and not raw_topics:
        raise ApiDefinitionError("rpcs/topics must contain at least one entry")
    for index, raw_rpc in enumerate(raw_rpcs):
        if not isinstance(raw_rpc, dict):
            raise ApiDefinitionError(f"rpcs[{index}] must be an object")
        reject_unknown_properties(
            raw_rpc, ("name", "request", "response"), f"rpcs[{index}]"
        )
        endpoint_name = key(raw_rpc.get("name"), f"rpcs[{index}].name")
        input_schema = uint32(raw_rpc.get("request", 0), f"rpcs[{index}].request", allow_zero=True)
        output_schema = uint32(raw_rpc.get("response", 0), f"rpcs[{index}].response", allow_zero=True)
        add_endpoint(endpoint_name, "rpc", input_schema, output_schema)
    for index, raw_topic in enumerate(raw_topics):
        if not isinstance(raw_topic, dict):
            raise ApiDefinitionError(f"topics[{index}] must be an object")
        reject_unknown_properties(
            raw_topic, ("name", "message"), f"topics[{index}]"
        )
        endpoint_name = key(raw_topic.get("name"), f"topics[{index}].name")
        message_schema = uint32(raw_topic.get("message"), f"topics[{index}].message")
        add_endpoint(endpoint_name, "topic", 0, message_schema)

    validate_generated_identifiers(enums, schemas, endpoints)

    return ApiDefinition(api_id, major, minor, tuple(sorted(enums, key=lambda item: item.name)),
                    tuple(sorted(schemas, key=lambda item: item.id)),
                    tuple(sorted(endpoints, key=lambda item: item.name)))


class ImcParser:
    """Recursive-descent parser for the small declaration-oriented IDL."""

    def __init__(self, text: str):
        self._tokens = tokenize_imc(text)
        self._index = 0

    def _current(self) -> IdlToken:
        return self._tokens[self._index]

    def _error(self, message: str, token: IdlToken | None = None) -> ApiDefinitionError:
        location = token or self._current()
        return ApiDefinitionError(
            f"line {location.line} column {location.column}: {message}"
        )

    def _accept(self, value: str) -> bool:
        if self._current().value != value:
            return False
        self._index += 1
        return True

    def _expect(self, value: str) -> IdlToken:
        token = self._current()
        if token.value != value:
            raise self._error(f"expected {value!r}, found {token.value!r}", token)
        self._index += 1
        return token

    def _atom(self, what: str) -> IdlToken:
        token = self._current()
        if token.value in {"<eof>", "{", "}", "(", ")", ":", "=", ",", ";", "->"}:
            raise self._error(f"expected {what}, found {token.value!r}", token)
        self._index += 1
        return token

    def _skip_separators(self) -> None:
        while self._current().value in {",", ";"}:
            self._index += 1

    def _integer(self, what: str) -> int:
        token = self._atom(what)
        try:
            return int(token.value, 10)
        except ValueError as error:
            raise self._error(f"{what} must be a decimal integer", token) from error

    def parse(self) -> dict[str, Any]:
        if self._current().value == "{":
            raise self._error(
                "JSON is not an .imc interface; start with 'api <id> <major>.<minor>'"
            )
        self._expect("api")
        api_id = self._atom("API ID").value
        version_token = self._atom("version")
        version_match = re.fullmatch(r"([0-9]+)\.([0-9]+)", version_token.value)
        if not version_match:
            raise self._error("version must use <major>.<minor>", version_token)
        self._skip_separators()

        enums: list[dict[str, Any]] = []
        schemas: list[dict[str, Any]] = []
        rpcs: list[dict[str, Any]] = []
        topics: list[dict[str, Any]] = []

        while self._current().value != "<eof>":
            declaration = self._atom("declaration").value
            if declaration == "enum":
                enums.append(self._parse_enum())
            elif declaration == "record":
                schemas.append(self._parse_record())
            elif declaration == "schema":
                raise self._error(
                    "schema wire IDs are no longer authored here; use 'record <name> { ... }'",
                    self._tokens[self._index - 1],
                )
            elif declaration == "rpc":
                rpc, inline = self._parse_rpc()
                rpcs.append(rpc)
                schemas.extend(inline)
            elif declaration == "topic":
                topic, inline = self._parse_topic()
                topics.append(topic)
                schemas.extend(inline)
            else:
                raise self._error(
                    f"unknown declaration {declaration!r}; expected enum, record, rpc, or topic",
                    self._tokens[self._index - 1],
                )
            self._skip_separators()

        return {
            "api": api_id,
            "version": {
                "major": int(version_match.group(1)),
                "minor": int(version_match.group(2)),
            },
            "enums": enums,
            "schemas": schemas,
            "rpcs": rpcs,
            "topics": topics,
        }

    def _parse_enum(self) -> dict[str, Any]:
        name = self._atom("enum name").value
        underlying = "int"
        if self._accept(":"):
            underlying = self._atom("enum underlying type").value
        self._expect("{")
        values = []
        self._skip_separators()
        while not self._accept("}"):
            if self._current().value == "<eof>":
                raise self._error(f"unterminated enum {name!r}; expected '}}'")
            value_name = self._atom("enum value name").value
            self._expect("=")
            values.append({"name": value_name, "value": self._integer("enum value")})
            self._skip_separators()
        return {"name": name, "underlying": underlying, "values": values}

    def _parse_record(self) -> dict[str, Any]:
        name = self._atom("record name").value
        self._expect("{")
        fields = self._parse_fields("record", name, "}")
        return {"name": name, "fields": fields}

    def _parse_fields(self, owner_kind: str, owner_name: str,
                      terminator: str) -> list[dict[str, Any]]:
        fields: list[dict[str, Any]] = []
        self._skip_separators()
        while not self._accept(terminator):
            if self._current().value == "<eof>":
                raise self._error(
                    f"unterminated {owner_kind} {owner_name!r}; expected {terminator!r}"
                )
            optional = self._accept("optional")
            field_type = self._atom("field type").value
            field_name = self._atom("field name").value
            fields.append({
                "name": field_name,
                "type": field_type,
                "optional": optional,
            })
            self._skip_separators()
        return fields

    def _parse_payload(self, owner_kind: str, owner_name: str,
                       synthesized_name: str, *, allow_empty: bool) -> tuple[str | None, dict[str, Any] | None]:
        self._expect("(")
        if self._accept(")"):
            if allow_empty:
                return None, None
            raise self._error(f"{owner_kind} {owner_name!r} requires a payload")
        first = self._current()
        next_value = self._tokens[self._index + 1].value
        if first.value != "optional" and next_value == ")":
            reference = self._atom("payload record").value
            self._expect(")")
            return reference, None
        fields = self._parse_fields(owner_kind, owner_name, ")")
        return synthesized_name, {"name": synthesized_name, "fields": fields}

    def _parse_rpc(self) -> tuple[dict[str, Any], list[dict[str, Any]]]:
        name = self._atom("RPC name").value
        request, request_record = self._parse_payload(
            "RPC", name, f"{name}_request", allow_empty=True
        )
        response: str | None = None
        response_record: dict[str, Any] | None = None
        if self._accept("->"):
            if self._current().value == "(":
                response, response_record = self._parse_payload(
                    "RPC response", name, f"{name}_reply", allow_empty=False
                )
            else:
                response = self._atom("response record").value
        rpc: dict[str, Any] = {"name": name}
        if request is not None:
            rpc["request"] = request
        if response is not None:
            rpc["response"] = response
        return rpc, [record for record in (request_record, response_record) if record is not None]

    def _parse_topic(self) -> tuple[dict[str, Any], list[dict[str, Any]]]:
        name = self._atom("Topic name").value
        message, message_record = self._parse_payload(
            "Topic", name, f"{name}_event", allow_empty=False
        )
        assert message is not None
        return {"name": name, "message": message}, ([] if message_record is None else [message_record])


def parse_imc(text: str) -> dict[str, Any]:
    return ImcParser(text).parse()


def value_name(record: Record) -> str:
    """A generated value must not collide with its payload constant."""
    return f"{camel(record.name)}Value"


LOCK_FORMAT = 1


def _unique_by_name(values: list[dict[str, Any]], what: str) -> dict[str, dict[str, Any]]:
    result: dict[str, dict[str, Any]] = {}
    for value in values:
        name = key(value.get("name"), f"{what} name")
        if name in result:
            raise ApiDefinitionError(f"duplicate {what} name: {name}")
        result[name] = value
    return result


def _canonical_source(source: dict[str, Any]) -> dict[str, Any]:
    """Remove declaration-order noise before comparing interface definitions."""
    return {
        "api": source["api"],
        "version": source["version"],
        "enums": [
            {
                **enum,
                "values": sorted(
                    enum.get("values", []),
                    key=lambda value: (value["value"], value["name"]),
                ),
            }
            for enum in sorted(source.get("enums", []), key=lambda enum: enum["name"])
        ],
        "schemas": [
            {
                **record,
                "fields": sorted(
                    record.get("fields", []), key=lambda field: field["name"]
                ),
            }
            for record in sorted(
                source.get("schemas", []), key=lambda record: record["name"]
            )
        ],
        "rpcs": sorted(source.get("rpcs", []), key=lambda endpoint: endpoint["name"]),
        "topics": sorted(
            source.get("topics", []), key=lambda endpoint: endpoint["name"]
        ),
    }


def _source_signature(source: dict[str, Any]) -> str:
    return json.dumps(
        _canonical_source(source),
        ensure_ascii=False,
        sort_keys=True,
        separators=(",", ":"),
    )


def _active_source_from_lock(snapshot: dict[str, Any]) -> dict[str, Any]:
    return {
        "api": snapshot["api"],
        "version": snapshot["version"],
        "enums": snapshot.get("enums", []),
        "schemas": [
            {
                "name": record["name"],
                "fields": [
                    {name: field[name] for name in ("name", "type", "optional")}
                    for field in record.get("fields", []) if not field.get("reserved", False)
                ],
            }
            for record in snapshot.get("schemas", [])
        ],
        "rpcs": snapshot.get("rpcs", []),
        "topics": snapshot.get("topics", []),
    }


def _validate_enum_evolution(previous: list[dict[str, Any]], current: list[dict[str, Any]]) -> None:
    old_enums = _unique_by_name(previous, "enum")
    new_enums = _unique_by_name(current, "enum")
    for enum_name, old_enum in old_enums.items():
        new_enum = new_enums.get(enum_name)
        if new_enum is None:
            raise ApiDefinitionError(f"enum {enum_name} was removed or renamed")
        if new_enum.get("underlying", "int") != old_enum.get("underlying", "int"):
            raise ApiDefinitionError(f"enum {enum_name} underlying type changed incompatibly")
        old_values = {value["name"]: value["value"] for value in old_enum["values"]}
        new_values = {value["name"]: value["value"] for value in new_enum["values"]}
        for value_name, value in old_values.items():
            if new_values.get(value_name) != value:
                raise ApiDefinitionError(
                    f"enum value {enum_name}.{value_name} was removed, renamed, or renumbered"
                )


def build_interface_lock(source: dict[str, Any], previous: dict[str, Any] | None) -> dict[str, Any]:
    """Assign permanent IDs and validate evolution against the interface lock."""
    api_id = api_key(source.get("api"), "api")
    version = source.get("version")
    if not isinstance(version, dict):
        raise ApiDefinitionError("version must be an object")
    major = uint32(version.get("major"), "version.major")
    minor = uint32(version.get("minor", 0), "version.minor", allow_zero=True)
    source_records = source.get("schemas", [])
    source_rpcs = source.get("rpcs", [])
    source_topics = source.get("topics", [])
    source_enums = source.get("enums", [])
    _unique_by_name(source_records, "record")
    _unique_by_name(source_rpcs + source_topics, "endpoint")

    if previous is not None:
        reject_unknown_properties(
            previous,
            ("format", "api", "version", "enums", "schemas", "rpcs", "topics"),
            "interface lock",
        )
        if previous.get("format") != LOCK_FORMAT:
            raise ApiDefinitionError(
                f"interface lock format must be {LOCK_FORMAT}, found {previous.get('format')!r}"
            )
        previous_api = api_key(previous.get("api"), "interface lock api")
        if previous_api != api_id:
            raise ApiDefinitionError(
                f"interface lock API ID {previous_api!r} does not match {api_id!r}"
            )
        previous_version = previous.get("version", {})
        previous_major = uint32(previous_version.get("major"), "interface lock version.major")
        previous_minor = uint32(
            previous_version.get("minor", 0), "interface lock version.minor", allow_zero=True
        )
        if major < previous_major:
            raise ApiDefinitionError(
                f"{api_id} major version cannot decrease ({previous_major} -> {major})"
            )
        if major > previous_major:
            previous = None
        elif minor < previous_minor:
            raise ApiDefinitionError(
                f"{api_id} minor version cannot decrease within major {major}"
            )

    if previous is None:
        schemas = []
        for record in source_records:
            schemas.append({
                "name": record["name"],
                "fields": [
                    {"id": field_id, **field, "reserved": False}
                    for field_id, field in enumerate(record.get("fields", []), 1)
                ],
            })
    else:
        _validate_enum_evolution(previous.get("enums", []), source_enums)
        old_records = _unique_by_name(previous.get("schemas", []), "ABI record")
        new_record_names = {record["name"] for record in source_records}
        missing_records = sorted(set(old_records).difference(new_record_names))
        if missing_records:
            raise ApiDefinitionError(
                f"record {missing_records[0]} was removed or renamed; bump the API major version"
            )
        schemas = []
        for source_record in source_records:
            record_name = source_record["name"]
            old_record = old_records.get(record_name)
            if old_record is None:
                fields = [
                    {"id": field_id, **field, "reserved": False}
                    for field_id, field in enumerate(source_record.get("fields", []), 1)
                ]
                schemas.append({"name": record_name, "fields": fields})
                continue

            old_fields = _unique_by_name(old_record.get("fields", []), f"field in {record_name}")
            source_fields = _unique_by_name(
                source_record.get("fields", []), f"field in {record_name}"
            )
            next_field_id = max((uint32(field.get("id"), f"field {record_name} ID")
                                 for field in old_record.get("fields", [])), default=0) + 1
            fields = []
            for source_field in source_record.get("fields", []):
                field_name = source_field["name"]
                old_field = old_fields.get(field_name)
                if old_field is not None:
                    if old_field.get("reserved", False):
                        raise ApiDefinitionError(
                            f"field {record_name}.{field_name} is reserved and cannot be reused"
                        )
                    for property_name in ("type", "optional"):
                        if source_field.get(property_name) != old_field.get(property_name):
                            raise ApiDefinitionError(
                                f"field {record_name}.{field_name} changed {property_name} incompatibly"
                            )
                    fields.append({
                        "id": uint32(old_field.get("id"), f"field {record_name}.{field_name} ID"),
                        **source_field,
                        "reserved": False,
                    })
                else:
                    if not source_field.get("optional", False):
                        raise ApiDefinitionError(
                            f"new field {record_name}.{field_name} must be optional in major {major}"
                        )
                    fields.append({"id": next_field_id, **source_field, "reserved": False})
                    next_field_id += 1
            for old_field in old_record.get("fields", []):
                if old_field["name"] in source_fields:
                    continue
                if not old_field.get("reserved", False) and not old_field.get("optional", False):
                    raise ApiDefinitionError(
                        f"required field {record_name}.{old_field['name']} cannot be removed"
                    )
                fields.append({**old_field, "reserved": True})
            if len(fields) > 64:
                raise ApiDefinitionError(
                    f"record {record_name} has exhausted its 64 permanent field IDs"
                )
            schemas.append({
                "name": record_name,
                "fields": sorted(fields, key=lambda field: field["id"]),
            })

        for kind in ("rpcs", "topics"):
            old_endpoints = _unique_by_name(previous.get(kind, []), kind[:-1])
            new_endpoints = _unique_by_name(source.get(kind, []), kind[:-1])
            for endpoint_name, old_endpoint in old_endpoints.items():
                if new_endpoints.get(endpoint_name) != old_endpoint:
                    raise ApiDefinitionError(
                        f"{kind[:-1]} {endpoint_name} was removed or changed incompatibly"
                    )

    snapshot = {
        "format": LOCK_FORMAT,
        "api": api_id,
        "version": {"major": major, "minor": minor},
        "enums": [
            {
                **enum,
                "values": sorted(
                    enum.get("values", []),
                    key=lambda value: (value["value"], value["name"]),
                ),
            }
            for enum in sorted(source_enums, key=lambda enum: enum["name"])
        ],
        "schemas": sorted(schemas, key=lambda record: record["name"]),
        "rpcs": sorted(source_rpcs, key=lambda endpoint: endpoint["name"]),
        "topics": sorted(source_topics, key=lambda endpoint: endpoint["name"]),
    }
    if previous is not None:
        old_source = _active_source_from_lock(previous)
        new_source = _active_source_from_lock(snapshot)
        if (_source_signature(old_source) != _source_signature(new_source)
                and minor == previous["version"].get("minor", 0)):
            raise ApiDefinitionError(
                f"{api_id} changed within major {major} without increasing its minor version"
            )
    return snapshot


def resolved_definition(snapshot: dict[str, Any]) -> ApiDefinition:
    schema_ids = {
        record["name"]: record_id
        for record_id, record in enumerate(snapshot["schemas"], 1)
    }

    def schema_id(name: str | None, role: str) -> int:
        if name is None:
            return 0
        result = schema_ids.get(name)
        if result is None:
            raise ApiDefinitionError(f"unknown {role} record {name!r}")
        return result

    raw = {
        "api": snapshot["api"],
        "version": snapshot["version"],
        "enums": snapshot.get("enums", []),
        "schemas": [
            {
                "id": record_id,
                "name": record["name"],
                "fields": [
                    {name: field[name] for name in ("id", "name", "type", "optional")}
                    for field in record.get("fields", []) if not field.get("reserved", False)
                ],
            }
            for record_id, record in enumerate(snapshot["schemas"], 1)
        ],
        "rpcs": [
            {
                "name": rpc["name"],
                "request": schema_id(rpc.get("request"), "request"),
                "response": schema_id(rpc.get("response"), "response"),
            }
            for rpc in snapshot.get("rpcs", [])
        ],
        "topics": [
            {"name": topic["name"], "message": schema_id(topic.get("message"), "message")}
            for topic in snapshot.get("topics", [])
        ],
    }
    return parse_api_definition(raw)


def emit_interface_lock(snapshot: dict[str, Any]) -> str:
    return json.dumps(snapshot, ensure_ascii=False, indent=2) + "\n"


IMC_CPP_TYPES = {
    "bool": "bool",
    "int": "int",
    "float": "float",
    "int64": "std::int64_t",
    "uint64": "std::uint64_t",
    "double": "double",
    "string": "std::string",
    "bytes": "std::vector<std::uint8_t>",
    "object": "BML_ObjectRef",
    "vec2": "BML_Vec2",
    "vec3": "BML_Vec3",
    "mat4": "BML_Mat4",
    "array<bool>": "std::vector<bool>",
    "array<int>": "std::vector<int>",
    "array<float>": "std::vector<float>",
    "array<int64>": "std::vector<std::int64_t>",
    "array<uint64>": "std::vector<std::uint64_t>",
    "array<double>": "std::vector<double>",
    "array<string>": "std::vector<std::string>",
    "array<object>": "std::vector<BML_ObjectRef>",
    "array<vec2>": "std::vector<BML_Vec2>",
    "array<vec3>": "std::vector<BML_Vec3>",
    "array<mat4>": "std::vector<BML_Mat4>",
}

IMC_AS_TYPES = {
    "bool": "bool",
    "int": "int",
    "float": "float",
    "int64": "int64",
    "uint64": "uint64",
    "double": "double",
    "string": "string",
    "bytes": "array<uint8>",
    "object": "CKObject@",
    "vec2": "BML::Vec2",
    "vec3": "BML::Vec3",
    "mat4": "BML::Mat4",
    "array<bool>": "array<bool>",
    "array<int>": "array<int>",
    "array<float>": "array<float>",
    "array<int64>": "array<int64>",
    "array<uint64>": "array<uint64>",
    "array<double>": "array<double>",
    "array<string>": "array<string>",
    "array<object>": "array<CKObject@>",
    "array<vec2>": "array<BML::Vec2>",
    "array<vec3>": "array<BML::Vec3>",
    "array<mat4>": "array<BML::Mat4>",
}

IMC_AS_METHOD_SUFFIXES = {
    "bool": "Bool",
    "int": "Int",
    "float": "Float",
    "int64": "Int64",
    "uint64": "UInt64",
    "double": "Double",
    "string": "String",
    "bytes": "Bytes",
    "object": "Object",
    "vec2": "Vec2",
    "vec3": "Vec3",
    "mat4": "Mat4",
    "array<bool>": "BoolArray",
    "array<int>": "IntArray",
    "array<float>": "FloatArray",
    "array<int64>": "Int64Array",
    "array<uint64>": "UInt64Array",
    "array<double>": "DoubleArray",
    "array<string>": "StringArray",
    "array<object>": "ObjectArray",
    "array<vec2>": "Vec2Array",
    "array<vec3>": "Vec3Array",
    "array<mat4>": "Mat4Array",
}

IMC_WRITERS = {
    "bool": "WriteBool", "int": "WriteInt", "float": "WriteFloat",
    "int64": "WriteInt64", "uint64": "WriteUInt64", "double": "WriteDouble",
    "string": "WriteString", "bytes": "WriteBytes", "object": "WriteObject", "vec2": "WriteVec2",
    "vec3": "WriteVec3", "mat4": "WriteMat4", "array<bool>": "WriteBoolArray",
    "array<int>": "WriteIntArray", "array<float>": "WriteFloatArray",
    "array<int64>": "WriteInt64Array", "array<uint64>": "WriteUInt64Array",
    "array<double>": "WriteDoubleArray",
    "array<string>": "WriteStringArray", "array<object>": "WriteObjectArray",
    "array<vec2>": "WriteVec2Array", "array<vec3>": "WriteVec3Array",
    "array<mat4>": "WriteMat4Array",
}
IMC_READERS = {
    "bool": "ReadBool", "int": "ReadInt", "float": "ReadFloat",
    "int64": "ReadInt64", "uint64": "ReadUInt64", "double": "ReadDouble",
    "string": "ReadString", "bytes": "ReadBytes", "object": "ReadObject", "vec2": "ReadVec2",
    "vec3": "ReadVec3", "mat4": "ReadMat4", "array<bool>": "ReadBoolArray",
    "array<int>": "ReadIntArray", "array<float>": "ReadFloatArray",
    "array<int64>": "ReadInt64Array", "array<uint64>": "ReadUInt64Array",
    "array<double>": "ReadDoubleArray",
    "array<string>": "ReadStringArray", "array<object>": "ReadObjectArray",
    "array<vec2>": "ReadVec2Array", "array<vec3>": "ReadVec3Array",
    "array<mat4>": "ReadMat4Array",
}
IMC_LENGTH_DELIMITED_PAYLOAD_SIZES = {
    "object": 12,
    "vec2": 8, "vec3": 12, "mat4": 64,
}
IMC_ARRAY_ELEMENT_SIZES = {
    "array<bool>": 1, "array<int>": 4, "array<float>": 4,
    "array<int64>": 8, "array<uint64>": 8, "array<double>": 8,
    "array<object>": 12, "array<vec2>": 8, "array<vec3>": 12,
    "array<mat4>": 64,
}

ENUM_CPP_UNDERLYING_TYPES = {
    "int": "std::int32_t",
    "int64": "std::int64_t",
    "uint64": "std::uint64_t",
}
ENUM_WIRE_CPP_TYPES = {
    "int": "int",
    "int64": "std::int64_t",
    "uint64": "std::uint64_t",
}


def enum_definition(api: ApiDefinition, field_type: str) -> EnumDefinition | None:
    enum_name = enum_field_name(field_type)
    if enum_name is None:
        return None
    return next(enum for enum in api.enums if enum.name == enum_name)


def imc_field_wire_type(api: ApiDefinition, field_type: str) -> str:
    enum = enum_definition(api, field_type)
    return enum.underlying if enum is not None else field_type


def imc_field_cpp_type(api: ApiDefinition, field_type: str, namespace: str) -> str:
    enum = enum_definition(api, field_type)
    return f"BML::Imc::Generated::{namespace}::{camel(enum.name)}" if enum is not None else IMC_CPP_TYPES[field_type]


def enum_cpp_literal(enum: EnumDefinition, value: int) -> str:
    if enum.underlying == "int":
        return "(-2147483647 - 1)" if value == -(1 << 31) else str(value)
    if enum.underlying == "int64":
        if value == -(1 << 63):
            return "(-INT64_C(9223372036854775807) - 1)"
        if value < 0:
            return f"-INT64_C({-value})"
        return f"INT64_C({value})"
    return f"UINT64_C({value})"


def append_imc_codec(lines: list[str], record: Record) -> None:
    """Emit the field table and the three one-line codec entry points."""
    name = camel(record.name)
    value = value_name(record)
    if record.fields:
        lines.append(f"inline constexpr ::BML::Imc::Wire::FieldCodec<{value}> {name}Fields[] = {{")
        for field in record.fields:
            member = camel(field.name)
            presence = f", &{value}::Has{member}" if field.optional else ""
            lines.append(
                f"    ::BML::Imc::Wire::Field<&{value}::{member}{presence}>({name}Field::{member}),"
            )
        lines.append("};")
        table = f"{name}Fields"
        size_call = f"::BML::Imc::Wire::EncodedSize(value, {table})"
        encode_call = f"::BML::Imc::Wire::Encode(value, data, size, {table})"
        decode_call = f"::BML::Imc::Wire::Decode(message, out, {table})"
    else:
        size_call = f"::BML::Imc::Wire::EncodedSize<{value}>(value, nullptr, 0)"
        encode_call = f"::BML::Imc::Wire::Encode<{value}>(value, data, size, nullptr, 0)"
        decode_call = f"::BML::Imc::Wire::Decode<{value}>(message, out, nullptr, 0)"
    lines.extend([
        f"inline std::size_t Encoded{name}Size(const {value} &value) noexcept {{",
        f"    return {size_call};", "}",
        f"[[nodiscard]] inline int Encode{name}(const {value} &value, void *data, std::size_t size) noexcept {{",
        f"    return {encode_call};", "}",
        f"[[nodiscard]] inline int Decode{name}(const BML_ImcMessage &message, {value} &out) {{",
        f"    return {decode_call};", "}", "",
    ])


def append_imc_subscriptions(lines: list[str], api: ApiDefinition) -> None:
    """Alias one TopicSubscription per topic; the machinery lives in Imc.hpp."""
    schemas = {record.id: record for record in api.schemas}
    emitted = False
    for endpoint in api.endpoints:
        if endpoint.kind != "topic":
            continue
        output = schemas[endpoint.output_schema]
        lines.append(
            f"using {camel(endpoint.name)}Subscription = ::BML::Imc::TopicSubscription"
            f"<{value_name(output)}, &Decode{camel(output.name)}>;"
        )
        emitted = True
    if emitted:
        lines.append("")


def client_routes(api: ApiDefinition) -> list[tuple[str, str, str]]:
    """One row per resolved id, as (index name, RouteKind, route name constant)."""
    routes = [
        (f"Index{camel(record.name)}Payload", "Payload", f"{camel(record.name)}Payload")
        for record in api.schemas
    ]
    for endpoint in api.endpoints:
        name = camel(endpoint.name)
        kind = "Topic" if endpoint.kind == "topic" else "Rpc"
        routes.append((f"Index{name}{kind}", kind, f"{name}Route"))
    return routes


def append_imc_client(lines: list[str], api: ApiDefinition) -> None:
    schemas = {record.id: record for record in api.schemas}
    append_imc_subscriptions(lines, api)
    routes = client_routes(api)
    base = f"::BML::Imc::ClientBase<{len(routes)}>"
    lines.extend([
        f"class Client : public {base} {{", f"    using Base = {base};",
        "    static constexpr ::BML::Imc::RouteBinding Routes[] = {",
    ])
    for _, kind, route in routes:
        lines.append(f"        {{::BML::Imc::RouteKind::{kind}, {route}}},")
    lines.append("    };")
    lines.append("    enum : std::size_t {")
    for index_name, _, _ in routes:
        lines.append(f"        {index_name},")
    lines.extend(["    };", "", "public:", "    Client() noexcept : Base(Routes) {}", ""])
    for endpoint in api.endpoints:
        if endpoint.kind == "topic":
            continue
        name = camel(endpoint.name)
        output = f"<{value_name(schemas[endpoint.output_schema])}>" if endpoint.output_schema else "<void>"
        lines.append(f"    using {name}Future = ::BML::Imc::RpcFuture{output};")
    lines.append("")
    for record in api.schemas:
        name = camel(record.name)
        lines.append(
            f"    BML_ImcPayloadTypeId {name}PayloadType() const noexcept "
            f"{{ return RouteId(Index{name}Payload); }}"
        )
    for endpoint in api.endpoints:
        name = camel(endpoint.name)
        if endpoint.kind == "topic":
            lines.append(
                f"    BML_ImcTopicId {name}TopicId() const noexcept "
                f"{{ return RouteId(Index{name}Topic); }}"
            )
        else:
            lines.extend([
                f"    BML_ImcRpcId {name}RpcId() const noexcept "
                f"{{ return RouteId(Index{name}Rpc); }}",
                f"    [[nodiscard]] int Is{name}Available(bool &out) const noexcept "
                f"{{ return RpcAvailable(Index{name}Rpc, out); }}",
            ])
    lines.append("")
    for endpoint in api.endpoints:
        name = camel(endpoint.name)
        if endpoint.kind == "rpc":
            output = schemas[endpoint.output_schema] if endpoint.output_schema else None
            output_name = camel(output.name) if output else ""
            output_value = value_name(output) if output else ""
            if endpoint.input_schema:
                input_record = schemas[endpoint.input_schema]
                input_name = camel(input_record.name)
                input_value = value_name(input_record)
                lines.extend([
                    f"    [[nodiscard]] int BeginCall{name}(const {input_value} &input, {name}Future &out, std::uint32_t timeoutMs = 5000u) noexcept {{",
                    "        ::BML::Imc::MessageBuffer buffer; BML_ImcMessage request{};",
                    f"        int status = ::BML::Imc::EncodeMessage(input, {input_name}PayloadType(), buffer, request, Encoded{input_name}Size, Encode{input_name});",
                ])
                if output:
                    lines.append(f"        return status == BML_OK ? ::BML::Imc::BeginRpc(Handle(), {name}RpcId(), &request, {output_name}PayloadType(), out, Decode{output_name}, timeoutMs) : status;")
                    call_signature = f"const {input_value} &input, {output_value} &out, std::uint32_t timeoutMs = 5000u"
                    await_expression = "future.AwaitResult(out, timeoutMs)"
                else:
                    lines.append(f"        return status == BML_OK ? ::BML::Imc::BeginRpc(Handle(), {name}RpcId(), &request, out, timeoutMs) : status;")
                    call_signature = f"const {input_value} &input, std::uint32_t timeoutMs = 5000u"
                    await_expression = "future.AwaitResult(timeoutMs)"
                lines.extend([
                    "    }",
                    f"    [[nodiscard]] int Call{name}({call_signature}) {{",
                    f"        {name}Future future; int status = BeginCall{name}(input, future, timeoutMs);",
                    f"        return status == BML_OK ? {await_expression} : status;", "    }",
                ])
            else:
                if output:
                    begin_expression = f"::BML::Imc::BeginRpc(Handle(), {name}RpcId(), nullptr, {output_name}PayloadType(), out, Decode{output_name}, timeoutMs)"
                    call_signature = f"{output_value} &out, std::uint32_t timeoutMs = 5000u"
                    await_expression = "future.AwaitResult(out, timeoutMs)"
                else:
                    begin_expression = f"::BML::Imc::BeginRpc(Handle(), {name}RpcId(), nullptr, out, timeoutMs)"
                    call_signature = "std::uint32_t timeoutMs = 5000u"
                    await_expression = "future.AwaitResult(timeoutMs)"
                lines.extend([
                    f"    [[nodiscard]] int BeginCall{name}({name}Future &out, std::uint32_t timeoutMs = 5000u) noexcept {{",
                    f"        return {begin_expression};", "    }",
                    f"    [[nodiscard]] int Call{name}({call_signature}) {{",
                    f"        {name}Future future; int status = BeginCall{name}(future, timeoutMs);",
                    f"        return status == BML_OK ? {await_expression} : status;", "    }",
                ])
        elif endpoint.kind == "topic":
            output = schemas[endpoint.output_schema]
            output_name = camel(output.name)
            output_value = value_name(output)
            lines.extend([
                f"    [[nodiscard]] int Publish{name}(const {output_value} &value, std::size_t *outDelivered = nullptr) noexcept {{",
                f"        return ::BML::Imc::Publish(Handle(), {name}TopicId(), {output_name}PayloadType(), value, Encoded{output_name}Size, Encode{output_name}, outDelivered);", "    }",
                f"    [[nodiscard]] int Get{name}SubscriberCount(std::size_t &outCount) const noexcept {{",
                f"        return ::BML::Imc::GetTopicSubscriberCount(Handle(), {name}TopicId(), &outCount);", "    }",
                f"    [[nodiscard]] int Subscribe{name}({name}Subscription &out, {name}Subscription::Handler handler, void *userdata = nullptr, std::uint32_t capacity = 256u,",
                "                     BML_ImcBackpressure backpressure = BML_IMC_BACKPRESSURE_DROP_OLDEST, BML_ImcExecution execution = BML_IMC_EXECUTION_GAME_THREAD) noexcept {",
                f"        return out.Open(Handle(), {name}TopicId(), {output_name}PayloadType(), handler, userdata, capacity, backpressure, execution);", "    }",
            ])
    lines.extend(["};", ""])


def rpc_binding_arguments(endpoint: Endpoint,
                          schemas: dict[int, Record]) -> tuple[str, str, str]:
    """The RpcBinding arguments, the request payload and the reply payload."""
    name = camel(endpoint.name)
    output = schemas[endpoint.output_schema] if endpoint.output_schema else None
    input_record = schemas[endpoint.input_schema] if endpoint.input_schema else None
    input_type = value_name(input_record) if input_record else "void"
    output_type = value_name(output) if output else "void"
    arguments = [input_type, output_type, f"{name}Handler"]
    if input_record:
        arguments.append(f"&Decode{camel(input_record.name)}")
    elif output:
        arguments.append("nullptr")
    if output:
        output_name = camel(output.name)
        arguments.extend([f"&Encoded{output_name}Size", f"&Encode{output_name}"])
    request_payload = (f"m_Transport.{camel(input_record.name)}PayloadType()"
                       if input_record else "BML_IMC_INVALID_ID")
    response_payload = (f"m_Transport.{camel(output.name)}PayloadType()"
                        if output else "BML_IMC_INVALID_ID")
    return ", ".join(arguments), request_payload, response_payload


def append_imc_provider(lines: list[str], api: ApiDefinition) -> None:
    schemas = {record.id: record for record in api.schemas}
    rpc_endpoints = [endpoint for endpoint in api.endpoints if endpoint.kind == "rpc"]
    if not rpc_endpoints:
        return
    lines.extend([
        "class Provider {", "public:", "    Provider() = default;", "    ~Provider() { (void)Close(); }",
        "    Provider(const Provider &) = delete;", "    Provider &operator=(const Provider &) = delete;",
    ])
    for endpoint in rpc_endpoints:
        name = camel(endpoint.name)
        output_value = value_name(schemas[endpoint.output_schema]) if endpoint.output_schema else ""
        input_value = value_name(schemas[endpoint.input_schema]) if endpoint.input_schema else ""
        if input_value and output_value:
            signature = f"int (*)(const {input_value} &, {output_value} &, void *)"
        elif input_value:
            signature = f"int (*)(const {input_value} &, void *)"
        elif output_value:
            signature = f"int (*)({output_value} &, void *)"
        else:
            signature = "int (*)(void *)"
        lines.append(f"    using {name}Handler = {signature};")
    lines.extend(["", "    struct Handlers {", "        void *Userdata = nullptr;",
                  "        BML_ImcExecution Execution = BML_IMC_EXECUTION_GAME_THREAD;"])
    for endpoint in rpc_endpoints:
        name = camel(endpoint.name)
        lines.append(f"        {name}Handler {name} = nullptr;")
    lines.extend([
        "    };", "",
        "    [[nodiscard]] int Open(const char *ownerId = nullptr) noexcept { const int status = Close(); return m_Transport.IsOpen() ? status : m_Transport.Open(ownerId); }",
        "    template<class Token, ::BML::Imc::EnableContextHandle<Token> = 0>",
        "    [[nodiscard]] int Open(Token token) noexcept { return Open(::BML::Context(token)); }",
        "    [[nodiscard]] int Open(const ::BML::Context &ctx) noexcept { const int status = Close(); return m_Transport.IsOpen() ? status : m_Transport.Open(ctx); }",
        "    [[nodiscard]] int Close() noexcept { const int status = m_Transport.Close(); if (!m_Transport.IsOpen()) ResetSlots(); return status; }",
        "    bool IsOpen() const noexcept { return m_Transport.IsOpen(); }",
        "    Client &Transport() noexcept { return m_Transport; }",
        "    const Client &Transport() const noexcept { return m_Transport; }", "",
        "    [[nodiscard]] int Start(const Handlers &handlers, const char *ownerId = nullptr) noexcept { return StartImpl(handlers, ownerId); }",
        "    template<class Token, ::BML::Imc::EnableContextHandle<Token> = 0>",
        "    [[nodiscard]] int Start(const Handlers &handlers, Token token) noexcept { return StartImpl(handlers, token); }",
        "    [[nodiscard]] int Start(const Handlers &handlers, const ::BML::Context &ctx) noexcept { return StartImpl(handlers, ctx); }",
        "private:",
        "    template<class Owner>",
        "    int StartImpl(const Handlers &handlers, const Owner &owner) noexcept {",
        "        if (IsOpen()) return BML_ERROR_ALREADY_EXISTS;",
        f"        if (!({' || '.join(f'handlers.{camel(endpoint.name)}' for endpoint in rpc_endpoints)})) return BML_ERROR_INVALID_PARAMETER;",
        "        if (handlers.Execution != BML_IMC_EXECUTION_GAME_THREAD && handlers.Execution != BML_IMC_EXECUTION_CALLER_THREAD) return BML_ERROR_INVALID_PARAMETER;",
        "        int status = m_Transport.Open(owner);",
    ])
    for endpoint in rpc_endpoints:
        name = camel(endpoint.name)
        lines.append(f"        if (status == BML_OK && handlers.{name}) status = Register{name}(handlers.{name}, handlers.Userdata, handlers.Execution);")
    lines.extend([
        "        if (status == BML_OK) return BML_OK;",
        "        const int cleanupStatus = Close();",
        "        return cleanupStatus == BML_OK || cleanupStatus == BML_ERROR_INVALID_HANDLE ? status : cleanupStatus;",
        "    }", "",
        "public:",
    ])
    for endpoint in rpc_endpoints:
        name = camel(endpoint.name)
        _, request_payload, response_payload = rpc_binding_arguments(endpoint, schemas)
        lines.extend([
            f"    [[nodiscard]] int Register{name}({name}Handler handler, void *userdata = nullptr, BML_ImcExecution execution = BML_IMC_EXECUTION_GAME_THREAD) noexcept {{",
            f"        return ::BML::Imc::RegisterRpc<{name}Binding>(m_Transport.Handle(), m_Transport.{name}RpcId(), m_{name}, handler, userdata, execution,",
            f"                                      {request_payload}, {response_payload});", "    }",
            f"    [[nodiscard]] int Unregister{name}() noexcept {{",
            f"        return ::BML::Imc::UnregisterRpc(m_Transport.Handle(), m_Transport.{name}RpcId(), m_{name});", "    }",
        ])
    lines.extend(["", "private:"])
    for endpoint in rpc_endpoints:
        name = camel(endpoint.name)
        arguments, _, _ = rpc_binding_arguments(endpoint, schemas)
        lines.append(f"    using {name}Binding = ::BML::Imc::RpcBinding<{arguments}>;")
    lines.extend(["", "    void ResetSlots() noexcept {"])
    for endpoint in rpc_endpoints:
        lines.append(f"        m_{camel(endpoint.name)} = {{}};")
    lines.extend(["    }", "", "    Client m_Transport;"])
    for endpoint in rpc_endpoints:
        name = camel(endpoint.name)
        lines.append(f"    {name}Binding::Slot m_{name}{{}};")
    lines.extend(["};", ""])


def emit_imc_header(api: ApiDefinition) -> str:
    """Emit typed values and stable IMC routes without a dynamic record API."""
    namespace = "::".join(camel(part) for part in api.api_id.split("."))
    lines = [
        "// Generated by tools/imc_codegen.py. Do not edit by hand.",
        "#pragma once",
        "",
        '#include "BML/Imc.hpp"',
        '#include "BML/ImcWire.hpp"',
        "#include <cstdint>",
        "#include <string>",
        "#include <utility>",
        "#include <vector>",
        "",
        f"namespace BML::Imc::Generated::{namespace} {{",
        f'inline constexpr const char ApiId[] = "{api.api_id}";',
        f"inline constexpr unsigned int Major = {api.major};",
        f"inline constexpr unsigned int Minor = {api.minor};",
        "",
    ]
    for enum in api.enums:
        enum_name = camel(enum.name)
        lines.append(f"enum class {enum_name} : {ENUM_CPP_UNDERLYING_TYPES[enum.underlying]} {{")
        for enum_value in enum.values:
            lines.append(
                f"    {camel(enum_value.name)} = {enum_cpp_literal(enum, enum_value.value)},"
            )
        lines.extend(["};", f"inline constexpr bool IsKnown{enum_name}({enum_name} value) noexcept {{", "    switch (value) {"])
        for enum_value in enum.values:
            lines.append(f"    case {enum_name}::{camel(enum_value.name)}:")
        lines.extend(["        return true;", "    default:", "        return false;", "    }", "}", ""])

    for record in api.schemas:
        record_name = camel(record.name)
        lines.append(
            f'inline constexpr const char {record_name}Payload[] = '
            f'"{api.api_id}/v{api.major}/payload/{record.name}";'
        )
        lines.append(f"namespace {record_name}Field {{")
        for field in record.fields:
            lines.append(f"inline constexpr std::uint32_t {camel(field.name)} = {field.id}u;")
        lines.append("}")
        lines.append(f"struct {value_name(record)} {{")
        for field in record.fields:
            member = camel(field.name)
            if field.optional:
                lines.append(f"    bool Has{member} = false;")
            lines.append(f"    {imc_field_cpp_type(api, field.type, namespace)} {member}{{}};")
        lines.extend(["};", ""])
        append_imc_codec(lines, record)

    for endpoint in api.endpoints:
        endpoint_name = camel(endpoint.name)
        route_kind = endpoint.kind
        lines.append(
            f'inline constexpr const char {endpoint_name}Route[] = '
            f'"{api.api_id}/v{api.major}/{route_kind}/{endpoint.name}";'
        )
    lines.append("")
    append_imc_client(lines, api)
    append_imc_provider(lines, api)
    lines.extend([f"}} // namespace BML::Imc::Generated::{namespace}", ""])
    return "\n".join(lines)


def imc_field_as_type(api: ApiDefinition, field_type: str) -> str:
    enum = enum_definition(api, field_type)
    if enum is None:
        return IMC_AS_TYPES[field_type]
    return camel(enum.name) if enum.underlying == "int" else enum.underlying


def imc_field_as_wire_type(api: ApiDefinition, field_type: str) -> str:
    enum = enum_definition(api, field_type)
    return enum.underlying if enum is not None else field_type


def as_integer_literal(value: int, underlying: str) -> str:
    if underlying == "int":
        return "(-2147483647 - 1)" if value == -(1 << 31) else str(value)
    if underlying == "int64":
        if value == -(1 << 63):
            return "(-int64(9223372036854775807) - 1)"
        return f"int64({value})"
    return f"uint64({value})"


def append_as_namespace_open(lines: list[str], segments: list[str]) -> None:
    for segment in segments:
        lines.extend([f"namespace {segment} {{", ""])


def append_as_namespace_close(lines: list[str], segments: list[str]) -> None:
    for segment in reversed(segments):
        lines.extend([f"}} // namespace {segment}", ""])


def append_as_record(lines: list[str], api: ApiDefinition, record: Record) -> None:
    name = camel(record.name)
    lines.append(f"class {name} {{")
    for field in record.fields:
        member = camel(field.name)
        if field.optional:
            lines.append(f"    bool Has{member} = false;")
        lines.append(f"    {imc_field_as_type(api, field.type)} {member};")
    lines.extend(["}", ""])

    lines.extend([
        f"BML::Detail::ImcRecord@ _Encode{name}(const {name} &in value) {{",
        "    BML::Detail::ImcRecord@ record = BML::Detail::ImcRecord();",
    ])
    for field in record.fields:
        member = camel(field.name)
        wire_type = imc_field_as_wire_type(api, field.type)
        suffix = IMC_AS_METHOD_SUFFIXES[wire_type]
        value = f"value.{member}"
        enum = enum_definition(api, field.type)
        if enum is not None and enum.underlying == "int":
            value = f"int({value})"
        prefix = f"    if (value.Has{member}) " if field.optional else "    "
        lines.append(f"{prefix}record.Write{suffix}({field.id}, {value});")
    lines.extend(["    return record;", "}", ""])

    lines.extend([
        f"int _Decode{name}(const BML::Detail::ImcRecord &in record, {name} &out value) {{",
        f"    {name} decoded;",
        "    int status = record.Status;",
        "    if (status != BML::ERROR_OK) return status;",
    ])
    for field in record.fields:
        member = camel(field.name)
        wire_type = imc_field_as_wire_type(api, field.type)
        suffix = IMC_AS_METHOD_SUFFIXES[wire_type]
        enum = enum_definition(api, field.type)
        target = f"decoded.{member}"
        if enum is not None and enum.underlying == "int":
            target = f"raw{member}"
            lines.append(f"    int {target};")
        if field.optional:
            lines.extend([
                f"    if (record.Has({field.id})) {{",
                f"        status = record.Read{suffix}({field.id}, {target});",
                "        if (status != BML::ERROR_OK) return status;",
            ])
            if enum is not None and enum.underlying == "int":
                enum_name = camel(enum.name)
                lines.extend([
                    f"        decoded.{member} = {enum_name}({target});",
                ])
            lines.extend([f"        decoded.Has{member} = true;", "    }"])
        else:
            lines.extend([
                f"    status = record.Read{suffix}({field.id}, {target});",
                "    if (status != BML::ERROR_OK) return status;",
            ])
            if enum is not None and enum.underlying == "int":
                enum_name = camel(enum.name)
                lines.extend([
                    f"    decoded.{member} = {enum_name}({target});",
                ])
    lines.extend(["    value = decoded;", "    return BML::ERROR_OK;", "}", ""])


def append_as_rpc(lines: list[str], api: ApiDefinition, endpoint: Endpoint,
                  schemas: dict[int, Record]) -> None:
    name = camel(endpoint.name)
    request = schemas.get(endpoint.input_schema)
    response = schemas.get(endpoint.output_schema)
    callback_args = "int status"
    if response is not None:
        callback_args += f", const {camel(response.name)} &in response"
    lines.extend([
        f"funcdef void {name}Callback({callback_args});",
        f"class _{name}Completion {{",
        f"    {name}Callback@ Callback;",
        f"    _{name}Completion({name}Callback@ callback) {{ @Callback = callback; }}",
        "    void Invoke(int status, const BML::Detail::ImcRecord &in record) {",
    ])
    if response is not None:
        response_name = camel(response.name)
        lines.extend([
            f"        {response_name} value;",
            f"        if (status == BML::ERROR_OK) status = _Decode{response_name}(record, value);",
            "        if (Callback !is null) Callback(status, value);",
        ])
    else:
        lines.append("        if (Callback !is null) Callback(status);")
    lines.extend(["    }", "}", ""])

    request_parameter = ""
    if request is not None:
        request_parameter = f", const {camel(request.name)} &in request"
    lines.extend([
        f"int Is{name}Available(const BML::ModContext &in ctx, bool &out available) {{",
        f'    return BML::Detail::IsImcRpcAvailable(ctx, "{api.api_id}/v{api.major}/rpc/{endpoint.name}", available);',
        "}",
        "",
        f"BML::ImcRequestRef@ BeginCall{name}(const BML::ModContext &in ctx{request_parameter},",
        f"                                    {name}Callback@ callback, uint timeoutMs = 5000) {{",
    ])
    if request is not None:
        lines.append(
            f"    BML::Detail::ImcRecord@ requestRecord = _Encode{camel(request.name)}(request);"
        )
        request_payload = f"{api.api_id}/v{api.major}/payload/{request.name}"
    else:
        lines.append("    BML::Detail::ImcRecord@ requestRecord = BML::Detail::ImcRecord();")
        request_payload = ""
    response_payload = (
        f"{api.api_id}/v{api.major}/payload/{response.name}" if response is not None else ""
    )
    lines.extend([
        f"    _{name}Completion@ adapter = _{name}Completion(callback);",
        "    BML::Detail::ImcCompletion@ completion = BML::Detail::ImcCompletion(adapter.Invoke);",
        f'    return BML::Detail::CallImc(ctx, "{api.api_id}/v{api.major}/rpc/{endpoint.name}",',
        f'                                 "{request_payload}", "{response_payload}",',
        "                                 requestRecord, completion, timeoutMs);",
        "}",
        "",
    ])


def append_as_topic(lines: list[str], api: ApiDefinition, endpoint: Endpoint,
                    schemas: dict[int, Record]) -> None:
    name = camel(endpoint.name)
    message = schemas[endpoint.output_schema]
    message_name = camel(message.name)
    lines.extend([
        f"funcdef void {name}Callback(int status, const {message_name} &in message);",
        f"class _{name}Subscription {{",
        f"    {name}Callback@ Callback;",
        f"    _{name}Subscription({name}Callback@ callback) {{ @Callback = callback; }}",
        "    void Invoke(int status, const BML::Detail::ImcRecord &in record) {",
        f"        {message_name} value;",
        f"        if (status == BML::ERROR_OK) status = _Decode{message_name}(record, value);",
        "        if (Callback !is null) Callback(status, value);",
        "    }",
        "}",
        "",
        f"BML::ImcSubscriptionRef@ Subscribe{name}(const BML::ModContext &in ctx,",
        f"                                      {name}Callback@ callback, uint capacity = 256) {{",
        f"    _{name}Subscription@ adapter = _{name}Subscription(callback);",
        "    BML::Detail::ImcTopicCallback@ receiver = BML::Detail::ImcTopicCallback(adapter.Invoke);",
        f'    return BML::Detail::SubscribeImc(ctx, "{api.api_id}/v{api.major}/topic/{endpoint.name}",',
        f'                                      "{api.api_id}/v{api.major}/payload/{message.name}",',
        "                                      receiver, capacity);",
        "}",
        "",
        f"int Publish{name}(const BML::ModContext &in ctx, const {message_name} &in message) {{",
        "    uint64 ignored = 0;",
        f"    return Publish{name}(ctx, message, ignored);",
        "}",
        "",
        f"int Publish{name}(const BML::ModContext &in ctx, const {message_name} &in message,",
        "                   uint64 &out delivered) {",
        f"    BML::Detail::ImcRecord@ record = _Encode{message_name}(message);",
        f'    return BML::Detail::PublishImc(ctx, "{api.api_id}/v{api.major}/topic/{endpoint.name}",',
        f'                                    "{api.api_id}/v{api.major}/payload/{message.name}",',
        "                                    record, delivered);",
        "}",
        "",
        f"int Get{name}SubscriberCount(const BML::ModContext &in ctx, uint64 &out count) {{",
        f'    return BML::Detail::GetImcSubscriberCount(ctx, "{api.api_id}/v{api.major}/topic/{endpoint.name}", count);',
        "}",
        "",
    ])


def append_as_rpc_provider_adapter(lines: list[str], api: ApiDefinition,
                                   endpoint: Endpoint,
                                   schemas: dict[int, Record]) -> None:
    name = camel(endpoint.name)
    request = schemas.get(endpoint.input_schema)
    response = schemas.get(endpoint.output_schema)
    handler_args: list[str] = []
    if request is not None:
        handler_args.append(f"const {camel(request.name)} &in request")
    if response is not None:
        handler_args.append(f"{camel(response.name)} &out response")
    lines.extend([
        f"funcdef int {name}Handler({', '.join(handler_args)});",
        f"class _{name}ProviderDispatch {{",
        f"    {name}Handler@ Callback;",
        f"    _{name}ProviderDispatch({name}Handler@ callback) {{ @Callback = callback; }}",
        "    void Invoke(const BML::Detail::ImcRecord &in record,",
        "                BML::Detail::ImcReply &inout reply) {",
        "        int status = BML::ERROR_OK;",
    ])
    if request is not None:
        request_name = camel(request.name)
        lines.extend([
            f"        {request_name} request;",
            f"        status = _Decode{request_name}(record, request);",
        ])
    if response is not None:
        lines.append(f"        {camel(response.name)} response;")
    lines.append("        if (status == BML::ERROR_OK && Callback is null) status = BML::ERROR_INVALID_PARAMETER;")
    call_args = []
    if request is not None:
        call_args.append("request")
    if response is not None:
        call_args.append("response")
    lines.append(
        f"        if (status == BML::ERROR_OK) status = Callback({', '.join(call_args)});"
    )
    if response is not None:
        response_name = camel(response.name)
        lines.extend([
            "        if (status == BML::ERROR_OK) {",
            f"            BML::Detail::ImcRecord@ responseRecord = _Encode{response_name}(response);",
            "            reply.Complete(responseRecord.Status, responseRecord);",
            "        } else {",
            "            reply.Complete(status);",
            "        }",
        ])
    else:
        lines.append("        reply.Complete(status);")
    lines.extend(["    }", "}", ""])


def append_as_provider(lines: list[str], api: ApiDefinition,
                       schemas: dict[int, Record]) -> None:
    rpc_endpoints = [endpoint for endpoint in api.endpoints if endpoint.kind == "rpc"]
    if not rpc_endpoints:
        return
    for endpoint in rpc_endpoints:
        append_as_rpc_provider_adapter(lines, api, endpoint, schemas)

    lines.extend(["class Handlers {"])
    for endpoint in rpc_endpoints:
        name = camel(endpoint.name)
        lines.append(f"    {name}Handler@ {name};")
    lines.extend(["}", "", "class Provider {",
                  "    private BML::Detail::ImcProviderRef@ _Transport;", "",
                  "    bool IsOpen() const {",
                  "        return _Transport !is null && _Transport.IsOpen;",
                  "    }", "",
                  "    int Open(const BML::ModContext &in ctx) {",
                  "        int closeStatus = Close();",
                  "        if (IsOpen()) return closeStatus;",
                  "        @_Transport = BML::Detail::OpenImcProvider(ctx);",
                  "        if (_Transport is null) return BML::ERROR_OUT_OF_MEMORY;",
                  "        int status = _Transport.Status;",
                  "        if (status != BML::ERROR_OK) @_Transport = null;",
                  "        return status;",
                  "    }", "",
                  "    int Start(const BML::ModContext &in ctx, const Handlers &in handlers) {"])
    any_handler = " || ".join(f"handlers.{camel(endpoint.name)} !is null"
                              for endpoint in rpc_endpoints)
    lines.extend([
        "        if (IsOpen()) return BML::ERROR_ALREADY_EXISTS;",
        f"        if (!({any_handler})) return BML::ERROR_INVALID_PARAMETER;",
        "        int status = Open(ctx);",
    ])
    for endpoint in rpc_endpoints:
        name = camel(endpoint.name)
        lines.append(
            f"        if (status == BML::ERROR_OK && handlers.{name} !is null) "
            f"status = Register{name}(handlers.{name});"
        )
    lines.extend([
        "        if (status == BML::ERROR_OK) return status;",
        "        int cleanupStatus = Close();",
        "        return cleanupStatus == BML::ERROR_OK || cleanupStatus == BML::ERROR_INVALID_HANDLE",
        "                   ? status : cleanupStatus;",
        "    }",
        "",
    ])
    for endpoint in rpc_endpoints:
        name = camel(endpoint.name)
        request = schemas.get(endpoint.input_schema)
        response = schemas.get(endpoint.output_schema)
        request_payload = (f"{api.api_id}/v{api.major}/payload/{request.name}"
                           if request is not None else "")
        response_payload = (f"{api.api_id}/v{api.major}/payload/{response.name}"
                            if response is not None else "")
        lines.extend([
            f"    int Register{name}({name}Handler@ handler) {{",
            "        if (!IsOpen()) return BML::ERROR_INVALID_HANDLE;",
            "        if (handler is null) return BML::ERROR_INVALID_PARAMETER;",
            f"        _{name}ProviderDispatch@ adapter = _{name}ProviderDispatch(handler);",
            "        BML::Detail::ImcRpcHandler@ dispatch = BML::Detail::ImcRpcHandler(adapter.Invoke);",
            f'        return _Transport._RegisterRpc("{api.api_id}/v{api.major}/rpc/{endpoint.name}",',
            f'                                       "{request_payload}", "{response_payload}", dispatch);',
            "    }",
            f"    int Unregister{name}() {{",
            "        if (!IsOpen()) return BML::ERROR_INVALID_HANDLE;",
            f'        return _Transport._UnregisterRpc("{api.api_id}/v{api.major}/rpc/{endpoint.name}");',
            "    }",
            "",
        ])
    lines.extend([
        "    int Close() {",
        "        if (_Transport is null) return BML::ERROR_OK;",
        "        int status = _Transport.Close();",
        "        if (!_Transport.IsOpen) @_Transport = null;",
        "        return status;",
        "    }",
        "",
    ])
    for endpoint in api.endpoints:
        if endpoint.kind != "topic":
            continue
        name = camel(endpoint.name)
        message = schemas[endpoint.output_schema]
        message_name = camel(message.name)
        lines.extend([
            f"    int Publish{name}(const {message_name} &in message) {{",
            "        uint64 ignored = 0;",
            f"        return Publish{name}(message, ignored);",
            "    }",
            f"    int Publish{name}(const {message_name} &in message, uint64 &out delivered) {{",
            "        if (!IsOpen()) { delivered = 0; return BML::ERROR_INVALID_HANDLE; }",
            f"        BML::Detail::ImcRecord@ record = _Encode{message_name}(message);",
            f'        return _Transport._Publish("{api.api_id}/v{api.major}/topic/{endpoint.name}",',
            f'                                   "{api.api_id}/v{api.major}/payload/{message.name}",',
            "                                   record, delivered);",
            "    }",
            f"    int Get{name}SubscriberCount(uint64 &out count) const {{",
            "        if (!IsOpen()) { count = 0; return BML::ERROR_INVALID_HANDLE; }",
            f'        return _Transport._GetSubscriberCount("{api.api_id}/v{api.major}/topic/{endpoint.name}", count);',
            "    }",
            "",
        ])
    lines.extend(["}", ""])


def emit_imc_script(api: ApiDefinition) -> str:
    """Emit the author-facing AngelScript facade over BML's stable IMC bridge."""
    segments = [camel(part) for part in api.api_id.split(".")]
    schemas = {record.id: record for record in api.schemas}
    lines = [
        "// Generated by tools/imc_codegen.py. Do not edit by hand.",
        "// Include this file from an ASMod; wire details below are generated-only.",
        "",
    ]
    append_as_namespace_open(lines, segments)
    lines.extend([
        f'const string API_ID = "{api.api_id}";',
        f"const uint API_MAJOR = {api.major};",
        f"const uint API_MINOR = {api.minor};",
        "",
    ])
    for enum in api.enums:
        enum_name = camel(enum.name)
        if enum.underlying == "int":
            lines.append(f"enum {enum_name} {{")
            for enum_value in enum.values:
                lines.append(
                    f"    {camel(enum_value.name)} = {as_integer_literal(enum_value.value, enum.underlying)},"
                )
            lines.extend(["}", ""])
        else:
            lines.append(f"namespace {enum_name} {{")
            for enum_value in enum.values:
                lines.append(
                    f"    const {enum.underlying} {camel(enum_value.name)} = "
                    f"{as_integer_literal(enum_value.value, enum.underlying)};"
                )
            lines.extend(["}", ""])
        lines.extend([f"bool IsKnown{enum_name}({enum.underlying} value) {{", "    switch (value) {"])
        for enum_value in enum.values:
            lines.append(f"    case {as_integer_literal(enum_value.value, enum.underlying)}:")
        lines.extend(["        return true;", "    default:", "        return false;", "    }", "}", ""])

    for record in api.schemas:
        append_as_record(lines, api, record)
    for endpoint in api.endpoints:
        if endpoint.kind == "rpc":
            append_as_rpc(lines, api, endpoint, schemas)
        else:
            append_as_topic(lines, api, endpoint, schemas)
    append_as_provider(lines, api, schemas)
    append_as_namespace_close(lines, segments)
    return "\n".join(lines)


def write_if_changed(path: Path, text: str, check: bool) -> bool:
    current = path.read_text(encoding="utf-8") if path.exists() else None
    if current == text:
        return False
    if check:
        raise ApiDefinitionError(f"generated output is stale: {path}")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8", newline="\n")
    return True


def load_imc_source(path: Path, role: str) -> dict[str, Any]:
    try:
        return parse_imc(path.read_text(encoding="utf-8"))
    except (OSError, UnicodeError, ApiDefinitionError) as error:
        raise ApiDefinitionError(f"{role} {path}: {error}") from error


def load_interface_lock(path: Path) -> dict[str, Any]:
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except FileNotFoundError as error:
        raise ApiDefinitionError(
            f"interface lock {path} does not exist; run with --update-lock once"
        ) from error
    except (OSError, UnicodeError, json.JSONDecodeError) as error:
        raise ApiDefinitionError(f"interface lock {path}: {error}") from error
    if not isinstance(value, dict):
        raise ApiDefinitionError(f"interface lock {path}: top-level value must be an object")
    return value


def update_lock_instruction(command: str | None) -> str:
    if command:
        return f"run {command}"
    return "run with --update-lock once"


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--input", action="append", type=Path, required=True,
                        help=".imc interface input")
    parser.add_argument("--out-dir", type=Path, required=True,
                        help="directory for generated *_imc.hpp headers")
    parser.add_argument("--script-out-dir", type=Path,
                        help="optional directory for generated *_imc.as ASMod facades")
    parser.add_argument(
        "--update-lock", action="store_true",
        help="create or update each adjacent .imc.lock snapshot before generation",
    )
    parser.add_argument(
        "--update-lock-command",
        help="command shown when an interface lock is missing or stale",
    )
    parser.add_argument("--expected-api-id",
                        help="require a single input to declare this API ID (used by CMake output tracking)")
    parser.add_argument("--check", action="store_true", help="fail instead of rewriting stale output")
    args = parser.parse_args(argv)
    try:
        if args.update_lock and args.check:
            raise ApiDefinitionError("--update-lock and --check cannot be used together")
        api_definitions: list[ApiDefinition] = []
        lock_outputs: list[tuple[Path, str]] = []
        for input_path in args.input:
            if input_path.suffix != ".imc":
                raise ApiDefinitionError(f"input must use the .imc extension: {input_path}")
            source = load_imc_source(input_path, "input")
            lock_path = input_path.with_suffix(".imc.lock")
            previous = None
            if lock_path.exists():
                previous = load_interface_lock(lock_path)
            elif not args.update_lock:
                raise ApiDefinitionError(
                    f"interface lock {lock_path} does not exist; "
                    f"{update_lock_instruction(args.update_lock_command)}"
                )
            snapshot = build_interface_lock(source, previous)
            snapshot_text = emit_interface_lock(snapshot)
            if not args.update_lock and (
                previous is None or emit_interface_lock(previous) != snapshot_text
            ):
                raise ApiDefinitionError(
                    f"interface lock is stale: {lock_path}; review the change and "
                    f"{update_lock_instruction(args.update_lock_command)}"
                )
            api_definitions.append(resolved_definition(snapshot))
            lock_outputs.append((lock_path, snapshot_text))
        if args.expected_api_id is not None:
            expected_api_id = api_key(args.expected_api_id, "--expected-api-id")
            if len(api_definitions) != 1:
                raise ApiDefinitionError("--expected-api-id requires exactly one --input")
            actual_api_id = api_definitions[0].api_id
            if actual_api_id != expected_api_id:
                raise ApiDefinitionError(
                    f"input {args.input[0]}: interface API ID {actual_api_id!r} does not match "
                    f"expected API ID {expected_api_id!r}"
                )
        seen_api_ids: set[str] = set()
        seen_output_paths: dict[str, str] = {}
        planned_outputs: list[tuple[Path, str]] = []
        for api in api_definitions:
            if api.api_id in seen_api_ids:
                raise ApiDefinitionError(f"duplicate API ID input: {api.api_id}")
            seen_api_ids.add(api.api_id)
            stem = api.api_id.replace(".", "_")
            output_path = args.out_dir / f"{stem}_imc.hpp"
            path_key = str(output_path.resolve()).casefold()
            previous_api_id = seen_output_paths.get(path_key)
            if previous_api_id is not None:
                raise ApiDefinitionError(
                    f"generated output path collision: API IDs {previous_api_id!r} "
                    f"and {api.api_id!r} both map to {output_path}"
                )
            seen_output_paths[path_key] = api.api_id
            planned_outputs.append((output_path, emit_imc_header(api)))
            if args.script_out_dir is not None:
                script_output_path = args.script_out_dir / f"{stem}_imc.as"
                script_path_key = str(script_output_path.resolve()).casefold()
                previous_api_id = seen_output_paths.get(script_path_key)
                if previous_api_id is not None:
                    raise ApiDefinitionError(
                        f"generated output path collision: API IDs {previous_api_id!r} "
                        f"and {api.api_id!r} both map to {script_output_path}"
                    )
                seen_output_paths[script_path_key] = api.api_id
                planned_outputs.append((script_output_path, emit_imc_script(api)))

        # No author-owned interface state changes until every input and generated
        # output has validated successfully.
        if args.update_lock:
            for lock_path, snapshot_text in lock_outputs:
                write_if_changed(lock_path, snapshot_text, False)
        for output_path, output_text in planned_outputs:
            write_if_changed(output_path, output_text, args.check)
    except (OSError, UnicodeError, ApiDefinitionError) as error:
        print(f"imc_codegen: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))

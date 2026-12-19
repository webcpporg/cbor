// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#include <webcpp/cbor/adapters/wire.hpp>
#include <webcpp/cbor/adapters/wire/codecs.hpp>
#include <webcpp/cbor/config.hpp>
#include <webcpp/cbor/views/item.hpp>

#include <boost/describe.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace {

// tag::model[]
struct file_entry {
    std::string name{};
    std::uint64_t size{};
};
BOOST_DESCRIBE_STRUCT(file_entry, (), (name, size))

struct manifest {
    std::vector<file_entry> files{};
    std::map<std::string, std::string> tags{};
};
BOOST_DESCRIBE_STRUCT(manifest, (), (files, tags))
// end::model[]

// tag::listing[]
/** The files of a manifest, ignoring every other key. */
struct listing {
    std::vector<file_entry> files{};
};
BOOST_DESCRIBE_STRUCT(listing, (), (files))
// end::listing[]

}  // namespace

// tag::name[]
// Every format writes and matches "length" for this member.
template <>
inline constexpr std::string_view webcpp::wire::field_name<&file_entry::size> = "length";
// end::name[]

namespace {

namespace cbor = webcpp::cbor;
namespace codecs = webcpp::codecs;
namespace wire = webcpp::wire;

void print_hex(std::vector<std::uint8_t> const& bytes) {
    constexpr std::string_view digits = "0123456789abcdef";
    for (auto const byte : bytes) {
        std::cout << digits[byte >> 4U] << digits[byte & 15U];
    }
    std::cout << '\n';
}

// tag::keys[]
/** Print each map key as its CBOR kind: an integer key stays an integer. */
struct key_printer {
    wire::flow operator()(wire::event const& e, boost::system::error_code& /*ec*/) const {
        if (e.where == wire::position::key) {
            if (e.kind == wire::event_kind::integer) {
                std::cout << " int " << (e.negative ? "-" : "")
                          << (e.negative ? e.argument + 1 : e.argument);
            } else if (e.kind == wire::event_kind::text) {
                std::cout << " text " << wire::as_text(e.data);
            }
        }
        return wire::flow::next;
    }
};

// end::keys[]

}  // namespace

int main() {
    // tag::codecs[]
    manifest const value{.files = {{.name = "demo", .size = 42}}, .tags = {{"kind", "sample"}}};
    // Deterministic profiles need storage for the previous and current keys.
    std::array<std::uint8_t, 256> keys{};
    cbor::format format;
    format.encoding.profile = cbor::encoding_profile::rfc8949_core_deterministic;
    format.workspace.key_bytes = cbor::writable_bytes(keys);
    auto const bytes = codecs::encode(format, value);
    if (!bytes) {
        return 1;
    }
    std::cout << "encoded " << bytes->size() << " bytes: ";
    print_hex(*bytes);
    auto const decoded = codecs::decode<manifest>(cbor::format(), *bytes);
    if (!decoded || decoded->files.size() != 1) {
        return 1;
    }
    std::cout << "decoded " << decoded->files[0].name << ' ' << decoded->files[0].size << '\n';
    // end::codecs[]

    // tag::stream[]
    // Typed parsing of two transport fragments, without a document index.
    manifest streamed;
    cbor::adapters::typed_reader<manifest> reader(streamed);
    cbor::adapters::wire_parser<decltype(reader)&> parser(
        cbor::adapters::wire_handler<decltype(reader)&>{reader});
    cbor::bytes_view const input(*bytes);
    std::size_t consumed = 0;
    for (auto const end : {input.size() / 2, input.size(), input.size()}) {
        auto const progress = parser.write_some(input.subspan(consumed, end - consumed));
        if (!progress) {
            return 1;
        }
        consumed += progress->consumed;
    }
    if (!parser.finish() || !reader.done()) {
        return 1;
    }
    std::cout << "streamed tag kind=" << streamed.tags.at("kind") << '\n';
    // end::stream[]

    // tag::project[]
    // Lazy projection: the ignored "tags" entry is skipped, never validated.
    auto document = cbor::views::read(input);
    if (!document) {
        return 1;
    }
    listing files;
    boost::system::error_code ec;
    cbor::adapters::project(document->root(), files, ec, {.unknown = wire::unknown_keys::ignore});
    if (ec) {
        return 1;
    }
    std::cout << "projected " << files.files.size() << " file\n";
    // end::project[]

    // tag::cursor[]
    // {1: "a", "b": 2, -3: "c"} through the shared pump and a key printer.
    std::vector<std::uint8_t> const mixed{
        0xa3, 0x01, 0x61, 0x61, 0x61, 0x62, 0x02, 0x22, 0x61, 0x63,
    };
    cbor::adapters::wire_cursor cursor(cbor::bytes_view(mixed), ec);
    key_printer printer;
    std::cout << "keys:";
    if (ec || wire::drive(cursor, printer, ec) != wire::drive_status::completed) {
        return 1;
    }
    std::cout << '\n';
    // end::cursor[]

    // tag::serializer[]
    // The pull serializer fills small caller buffers.
    cbor::adapters::serializer serializer;
    serializer.reset(&value, {.encoding = format.encoding, .workspace = format.workspace});
    std::array<std::byte, 8> buffer{};
    std::size_t reads = 0;
    std::size_t total = 0;
    while (!serializer.done()) {
        total += serializer.read(buffer, ec).size();
        if (ec) {
            return 1;
        }
        ++reads;
    }
    std::cout << "serialized " << total << " bytes in " << reads << " reads\n";
    // end::serializer[]
    return 0;
}

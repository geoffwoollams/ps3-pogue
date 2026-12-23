"""messages.py FILE.proto: C++ for the messages in it, as much of it as RPCS3's sources need to be compiled.
The messages are never sent: they pack to nothing, and nothing can be unpacked."""
import re, sys

text = re.sub(r"//[^\n]*", "", open(sys.argv[1]).read())
messages = {name: re.findall(r"(repeated\s+)?(\w+)\s+(\w+)\s*=\s*\d+\s*;", body) for name, body in re.findall(r"message\s+(\w+)\s*\{([^}]*)\}", text)}
plain = {"uint32": "std::uint32_t", "uint64": "std::uint64_t", "int32": "std::int32_t", "int64": "std::int64_t", "bool": "bool"}
print("""#pragma once
// Made by src/standins/messages.py
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace google::protobuf
{
	template <typename T>
	struct RepeatedPtrField : std::vector<T>
	{
		int size() const { return static_cast<int>(std::vector<T>::size()); }
		const T& Get(int i) const { return (*this)[i]; }
	};
}

namespace np2_structs
{
	struct Message
	{
		bool SerializeToString(std::string* out) const { out->clear(); return false; }
		std::string SerializeAsString() const { return {}; }
		bool ParseFromArray(const void*, int) { return false; }

	protected:
		static std::string text(std::string value) { return value; }
		static std::string text(const void* bytes, std::size_t size) { return {static_cast<const char*>(bytes), size}; }
	};
""")
# those that others are made of come first
done = []


def put(name):
    if name in done or name not in messages:
        return
    for _, kind, _ in messages[name]:
        put(kind)
    done.append(name)
    out = [f"\tclass {name} : public Message\n\t{{\n\tpublic:"]
    held = []
    for repeated, kind, field in messages[name]:
        field = field.lower()
        message = kind in messages
        words = kind in ("string", "bytes")
        # message types have the names of integers here
        of = kind if message else "std::string" if words else plain[kind]
        if repeated:
            held.append(f"google::protobuf::RepeatedPtrField<{of}> m_{field};")
            out.append(f"\t\tconst google::protobuf::RepeatedPtrField<{of}>& {field}() const {{ return m_{field}; }}")
            result = f"const {of}&" if message or words else of
            out.append(f"\t\t{result} {field}(int i) const {{ return m_{field}[i]; }}")
            out.append(f"\t\tint {field}_size() const {{ return m_{field}.size(); }}")
            if message:
                out.append(f"\t\t{of}* add_{field}() {{ return &m_{field}.emplace_back(); }}")
            elif words:
                out.append(f"\t\ttemplate <typename... A> void add_{field}(A&&... a) {{ m_{field}.push_back(text(std::forward<A>(a)...)); }}")
            else:
                out.append(f"\t\tvoid add_{field}({of} value) {{ m_{field}.push_back(value); }}")
        elif message:
            held.append(f"std::optional<{of}> m_{field};")
            out.append(f"\t\tbool has_{field}() const {{ return m_{field}.has_value(); }}")
            out.append(f"\t\tconst {of}& {field}() const {{ static const {of} none; return m_{field} ? *m_{field} : none; }}")
            out.append(f"\t\t{of}* mutable_{field}() {{ return m_{field} ? &*m_{field} : &m_{field}.emplace(); }}")
        elif words:
            held.append(f"std::string m_{field};")
            out.append(f"\t\tconst std::string& {field}() const {{ return m_{field}; }}")
            out.append(f"\t\ttemplate <typename... A> void set_{field}(A&&... a) {{ m_{field} = text(std::forward<A>(a)...); }}")
        else:
            held.append(f"{of} m_{field}{{}};")
            out.append(f"\t\t{of} {field}() const {{ return m_{field}; }}")
            out.append(f"\t\tvoid set_{field}({of} value) {{ m_{field} = value; }}")
    print("\n".join(out) + "\n\n\tprivate:\n\t\t" + "\n\t\t".join(held) + "\n\t};\n")


for each in messages:
    put(each)
print("}")

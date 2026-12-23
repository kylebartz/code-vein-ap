#include "base/memory.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

#include <cstddef>
#include <optional>
#include <span>
#include <string>

namespace cvap::memory {

namespace {

const Source* fake = nullptr;  // the test's memory, or nullptr for the process

bool readable_in_process(Address address, std::size_t size) {
#ifdef _WIN32
  if (address == 0) return false;
  MEMORY_BASIC_INFORMATION info;
  if (VirtualQuery(pointer(address), &info, sizeof info) == 0) return false;

  constexpr DWORD kReadable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ |
                              PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
  const Address end = memory::address(info.BaseAddress) + info.RegionSize;
  return info.State == MEM_COMMIT && (info.Protect & kReadable) != 0 &&
         (info.Protect & PAGE_GUARD) == 0 && address + size <= end;
#else
  // Only the fake memory of the native tests is checked.
  (void)address;
  (void)size;
  return false;
#endif
}

template <typename Char>
std::basic_string<Char> read_text(Address address) {
  if (!fake) return std::basic_string<Char>(pointer<const Char>(address));

  std::basic_string<Char> out;
  for (;; address += sizeof(Char)) {
    const auto c = read<Char>(address);
    if (c == Char{}) return out;
    out += c;
  }
}

}  // namespace

void set_source(const Source* source) { fake = source; }

std::span<const std::byte> view(Address address, std::size_t size) {
  if (fake != nullptr) return fake->view(address, size);
  return {pointer<const std::byte>(address), size};
}

std::span<const std::byte> checked_view(Address address, std::size_t size) {
  if (fake != nullptr) return fake->view(address, size);
  if (!readable_in_process(address, size)) return {};
  return view(address, size);
}

std::string read_string(Address address) { return read_text<char>(address); }
std::u16string read_u16string(Address address) { return read_text<char16_t>(address); }

std::optional<std::string> try_read_string(Address address, std::size_t max_length) {
  std::string out;
  for (std::size_t i = 0; i < max_length; ++i) {
    const std::optional<char> c = try_read<char>(address + i);
    if (!c) return std::nullopt;
    if (*c == '\0') break;
    out += *c;
  }
  return out;
}

void* pointer(Address address) {
  // NOLINTBEGIN(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr) -- memory
  return reinterpret_cast<void*>(address);
  // NOLINTEND(cppcoreguidelines-pro-type-reinterpret-cast,performance-no-int-to-ptr)
}

Address address(const void* pointer) {
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast) -- the memory boundary
  return reinterpret_cast<Address>(pointer);
}

}  // namespace cvap::memory

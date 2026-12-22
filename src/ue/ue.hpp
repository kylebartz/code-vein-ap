// The engine layer: names, objects and classes of UE 4.18 as this game lays them out
// (research/engine.md). Knows nothing about Code Vein; the addresses come from build/.
//
// Objects are read in place, without copies or locks: call these on the game thread
// (game_thread.hpp), where the engine doesn't move or free objects under us. Iteration skips
// objects the engine is still loading or destroying (the load guard): touching those from the
// game thread caused the co-op mod's "BitArrayIndex" assert.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace cvap::ue {

using Object = std::uintptr_t;  // a UObject*, 0 for none

// The engine's globals, found by build/: set before anything else here is used.
struct Globals {
  void** gnames = nullptr;        // FName::GetNames()'s static; null until the first name
  void* guobjectarray = nullptr;  // the FUObjectArray
};
void set_globals(const Globals& globals);

// True once the engine has names and objects (it may not have ticked yet: game_thread.hpp).
bool started();

// The text of a name (an FName's ComparisonIndex and Number), "" if it can't be read. Wide names
// come back as UTF-8. A Number above 0 is appended as _<Number - 1>, as the engine does.
std::string name(std::int32_t index, std::int32_t number = 0);

// What an object is.
Object class_of(Object object);
std::string object_name(Object object);  // NamePrivate
std::string class_name(Object object);   // its class's name
std::string path(Object object);         // Outer.Outer:Name as the engine prints paths

// The object array: every slot, including empty ones and objects the load guard skips.
int object_count();
Object object_at(int index, std::int32_t* internal_flags = nullptr);

// The load guard: true for an object the engine is still building or tearing down.
bool busy(Object object, std::int32_t internal_flags);

// Calls fn(Object) for every object the load guard lets through, in array order; fn returns false
// to stop. Returns the number of objects it left out.
template <typename Fn>
int for_each_object(Fn&& fn) {
  int skipped = 0;
  for (int i = 0, n = object_count(); i < n; ++i) {
    std::int32_t flags = 0;
    Object object = object_at(i, &flags);
    if (!object) continue;
    if (busy(object, flags)) {
      ++skipped;
      continue;
    }
    if (!fn(object)) break;
  }
  return skipped;
}

// Classes. A class is an object whose class is the class `Class`.
bool is_class(Object object);
Object super_class(Object cls);
bool is_a(Object object, Object cls);      // the object's class is cls or derives from it
Object find_class(std::string_view name);  // by short name ("GameEngine"), 0 if none
bool is_default_object(Object object);     // a class default object (Default__X)

}  // namespace cvap::ue

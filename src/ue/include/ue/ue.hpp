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
#include <vector>

namespace cvap::ue {

using Object = std::uintptr_t;  // a UObject*, 0 for none

// The engine's globals, found by build/: set before anything else here is used.
struct Globals {
  void** gnames = nullptr;        // FName::GetNames()'s static; null until the first name
  void* guobjectarray = nullptr;  // the FUObjectArray
  int process_event_slot = 0;     // UObject::ProcessEvent's vtable slot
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
Object outer(Object object);

// The object array: every slot, including empty ones and objects the load guard skips.
int object_count();
Object object_at(int index, std::int32_t* internal_flags = nullptr);

// The load guard: true for an object the engine is still building or tearing down.
bool busy(Object object, std::int32_t internal_flags);

// Calls fn(Object) for every object the load guard lets through, in array order; fn returns false
// to stop. Returns the number of objects it left out.
template <typename Fn>
int for_each_object(Fn fn) {
  int skipped = 0;
  for (int i = 0, n = object_count(); i < n; ++i) {
    std::int32_t flags = 0;
    const Object object = object_at(i, &flags);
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
Object default_object(Object cls);         // the class's default object, 0 if none
Object find_instance(Object cls);          // the first object that is_a cls and isn't a default

// Reflection: a struct's (class's, function's) own fields, not its super's.
int struct_size(Object structure);  // PropertiesSize: the instance size, a function's ParmsSize
int struct_alignment(Object structure);  // MinAlignment
struct Property {
  Object field = 0;
  std::string name;
  std::string type;  // the property's class: IntProperty, ObjectProperty, …
  int offset = 0;    // in the object, or in a function's parameters (a bool's: its byte)
  int size = 0;      // ElementSize
  int array_dim = 1;
  std::uint64_t flags = 0;    // EPropertyFlags (CPF_Parm 0x80, CPF_ReturnParm 0x400)
  std::uint8_t bit_mask = 0;  // a BoolProperty's bit in its byte (0xFF for a whole bool)
};
std::vector<Property> properties(Object structure);
std::vector<Object> functions(Object structure);
int property_offset(Object structure, std::string_view name);  // own or inherited; -1 if none

// Functions. A UFunction's layout is not stock 4.18 (research/engine.md).
Object find_function(std::string_view name);  // "Class:Function", inherited ones too; 0 if none
struct FunctionInfo {
  std::uint32_t flags = 0;  // EFunctionFlags (FUNC_Native 0x400, FUNC_Static 0x2000)
  int parms_size = 0;       // the parameter block's size
  int return_offset = -1;   // the return value's offset in it, -1 without one
  std::uintptr_t func =
      0;  // Func as stored: the exec thunk's stub (ProcessInternal's if not native)
  std::uintptr_t native = 0;  // a native function's exec thunk, its jmp stubs followed; else 0
};
FunctionInfo function_info(Object function);

// An enum's names and values.
struct EnumValue {
  std::string name;  // as stored: "EAppNetworkMode::Online" for an enum class
  std::int64_t value = 0;
};
std::vector<EnumValue> enum_values(Object enumeration);

// Calls a UFunction through the object's ProcessEvent, as Blueprints do: params points to the
// function's parameter block (parms_size bytes, parameters at their offsets), and the return
// value is written into it. A static function is called on its class's default object. Game
// thread only.
void call(Object object, Object function, void* params);

// The function a chain of 5-byte jmp stubs (Denuvo's, at original function addresses) leads to.
// A hooked function starts with a jmp too: follow before hooking, not after.
std::uintptr_t follow_jmps(std::uintptr_t address);

}  // namespace cvap::ue

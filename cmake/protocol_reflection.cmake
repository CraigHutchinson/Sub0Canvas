# Probe the actual language and library operations before adding a C++26-only target.
function(sub0canvas_check_protocol_reflection)
  include(CheckCXXSourceCompiles)
  set(CMAKE_CXX_STANDARD 26)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  set(CMAKE_CXX_EXTENSIONS OFF)
  string(APPEND CMAKE_REQUIRED_FLAGS " ${SUB0CANVAS_REFLECTION_FLAGS}")
  check_cxx_source_compiles([=[
    #include <meta>
    #include <vector>
    struct Probe { unsigned field; };
    consteval bool verify() {
      using namespace std::meta;
      const auto context = access_context::unchecked();
      const auto fields = nonstatic_data_members_of(^^Probe, context);
      return fields.size() == 1 && !members_of(^^Probe, context).empty() && bases_of(^^Probe, context).empty() && has_identifier(fields[0])
        && identifier_of(fields[0]) == "field" && !is_bit_field(fields[0]) && dealias(type_of(fields[0])) == (^^unsigned)
        && offset_of(fields[0]).bytes == 0 && offset_of(fields[0]).bits == 0
        && size_of(fields[0]) == sizeof(unsigned) && alignment_of(^^Probe) == alignof(Probe);
    }
    static_assert(verify());
    int main() {}
  ]=] SUB0CANVAS_REFLECTION_AVAILABLE)
  if(NOT SUB0CANVAS_REFLECTION_AVAILABLE)
    message(FATAL_ERROR "SUB0CANVAS_VERIFY_REFLECTION needs a compiler and standard library with C++26 <meta> layout queries. GCC 16 uses -freflection.")
  endif()
endfunction()

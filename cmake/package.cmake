# cmake -DSTAGE=<stage folder> -DDIST=<output folder> -DNAME=<zip name without .zip>
#       -DMTIME=@<seconds since 1970> -P cmake/package.cmake
# Zips everything in a release stage (laid out like the game folder) into <DIST>/<NAME>.zip, with
# the files in a fixed order and dated MTIME (the commit's time), and writes <DIST>/SHA256SUMS for
# the zip and each file in it, as `sha256sum -c` reads it. Run by `task package` (README,
# "Releases").
foreach(var STAGE DIST NAME MTIME)
    if(NOT DEFINED ${var})
        message(FATAL_ERROR "package.cmake needs -D${var}=")
    endif()
endforeach()

file(GLOB_RECURSE files RELATIVE "${STAGE}" "${STAGE}/*")
list(SORT files)
if(NOT files)
    message(FATAL_ERROR "Nothing staged in ${STAGE}: build the release preset first")
endif()
# A name in an anonymous namespace (MSVC mangling: ?A0x<hash>) carries a hash of the source file's
# absolute path, so a DLL holding one differs by build folder and can't be checked by rebuilding.
# Such names reach the DLL through RTTI (std::function, shared_ptr, exceptions): keep those types
# in named namespaces.
# A release holds no development command (docs/ARCHITECTURE.md): the registry's `help` title
# (src/dev/include/dev/registry.hpp, kHelpTitle) is in every DLL that has one.
foreach(file IN LISTS files)
    if(file MATCHES "\\.dll$")
        file(STRINGS "${STAGE}/${file}" commands REGEX "code-vein-ap development commands:")
        if(commands)
            message(
                FATAL_ERROR
                "${file} holds the development commands: release builds leave out src/dev/"
            )
        endif()
    endif()
endforeach()
foreach(file IN LISTS files)
    if(file MATCHES "\\.(dll|asi)$")
        file(STRINGS "${STAGE}/${file}" anonymous REGEX "@\\?A0x[0-9A-F]+@")
        if(anonymous)
            list(GET anonymous 0 first)
            message(
                FATAL_ERROR
                "${file} has names from anonymous namespaces, so it depends on the build folder: "
                "${first}. Move the type (or the function holding the lambda) into a named namespace."
            )
        endif()
    endif()
endforeach()

file(REMOVE_RECURSE "${DIST}")
file(MAKE_DIRECTORY "${DIST}")
set(zip "${DIST}/${NAME}.zip")
execute_process(
    COMMAND "${CMAKE_COMMAND}" -E tar cf "${zip}" --format=zip "--mtime=${MTIME}" -- ${files}
    WORKING_DIRECTORY "${STAGE}"
    COMMAND_ERROR_IS_FATAL ANY
)

file(SHA256 "${zip}" hash)
set(sums "${hash}  ${NAME}.zip\n")
foreach(file IN LISTS files)
    file(SHA256 "${STAGE}/${file}" hash)
    string(APPEND sums "${hash}  ${file}\n")
endforeach()
file(WRITE "${DIST}/SHA256SUMS" "${sums}")
message(STATUS "Packaged ${zip}")

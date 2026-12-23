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

# minimap: the server's minimap panel picture on the CPU (epic 0377, ticket 5202; research/05-graphics-composition/
# minimap-server.md section 3). Every .cpp in this folder is part of c5render. Configure again after adding a file
# (build.py always does).
file(GLOB _minimap_src ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
target_sources(c5render PRIVATE ${_minimap_src})

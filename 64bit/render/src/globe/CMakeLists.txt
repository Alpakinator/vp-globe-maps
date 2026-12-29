# globe: maps shaped as a Goldberg polyhedron: the flat world bent onto the sphere at draw time.
file(GLOB _globe_src ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
target_sources(c5render PRIVATE ${_globe_src})

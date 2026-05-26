serenity_component(
    Pyramid
    RECOMMENDED
    TARGETS Pyramid
)

compile_gml(Pyramid.gml PyramidGML.cpp pyramid_gml)

set(SOURCES
    Game.cpp
    main.cpp
    PyramidGML.cpp
)

serenity_app(Pyramid ICON app-pyramid)
target_link_libraries(Pyramid PRIVATE LibCards LibConfig LibGUI LibDesktop LibGfx LibCore LibMain LibURL)
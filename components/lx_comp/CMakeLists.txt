idf_component_register(
    SRCS "lx_comp.c" "lx_smooth.c"
    INCLUDE_DIRS "include"
    REQUIRES bsp
    PRIV_REQUIRES esp_driver_ppa esp_mm esp_timer heap lx_gfx
)

# lx_smooth runs on every picture an app presents with "Smooth edges" on: built for speed
set_source_files_properties(lx_smooth.c PROPERTIES COMPILE_OPTIONS "-O2")

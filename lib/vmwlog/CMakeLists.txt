add_definitions (
    -D_GNU_SOURCE # for vasprintf
)

add_convenience_library (vmwlog
    vmwgfx_msg.c
)

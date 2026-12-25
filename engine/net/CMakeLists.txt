find_package(unofficial-enet CONFIG REQUIRED)

# ENet's header brings the ones of the system's sockets; it stays inside enet.cpp and discovery.cpp.
near_module(net
    SOURCES
        client.cpp
        command_queue.cpp
        data_hash.cpp
        discovery.cpp
        enet.cpp
        host.cpp
        loopback.cpp
        playback.cpp
        world_state.cpp
    PUBLIC
        near::core
        near::data
        near::sim
    PRIVATE
        unofficial::enet::enet
        $<$<BOOL:${WIN32}>:iphlpapi>
        # What its package forgets to say that it needs.
        $<$<PLATFORM_ID:Windows>:ws2_32>
        $<$<PLATFORM_ID:Windows>:winmm>
)

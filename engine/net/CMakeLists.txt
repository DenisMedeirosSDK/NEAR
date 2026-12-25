find_package(unofficial-enet CONFIG REQUIRED)

# ENet's header brings the ones of the system's sockets; it stays inside enet.cpp.
near_module(net
    SOURCES
        client.cpp
        command_queue.cpp
        data_hash.cpp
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
)

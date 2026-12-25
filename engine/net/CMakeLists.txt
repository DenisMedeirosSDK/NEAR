find_package(unofficial-enet CONFIG REQUIRED)

# ENet's header brings the ones of the system's sockets; it stays inside enet.cpp.
near_module(net
    SOURCES
        enet.cpp
        loopback.cpp
    PUBLIC
        near::core
    PRIVATE
        near::sim
        unofficial::enet::enet
)

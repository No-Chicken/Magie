# 纯 C 协议库，不依赖任何 IDF 组件。acc_device_session.c 是给外设固件用的
# 参考实现，吧唧不需要，只由主机测试编译。
idf_component_register(
    SRCS "acc_frame.c" "acc_msg.c" "acc_host_session.c"
    INCLUDE_DIRS "include")

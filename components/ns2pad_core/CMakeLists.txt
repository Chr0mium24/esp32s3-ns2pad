# 纯 C 协议层：ESP-IDF 和 host 单测（test/Makefile）共用
idf_component_register(SRCS "np_dsu.c" "np_hori.c" "np_procon.c"
                       INCLUDE_DIRS "include")

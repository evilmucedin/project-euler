load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library")

package(default_visibility = ["//visibility:public"])

cc_library(
    name="intSorting",
    hdrs=[
        "intSorting.h",
        "intSortingRu.h",
    ],
    srcs=[
        "intSorting.cpp",
        "intSortingRu.cpp",
    ],
    copts=["-O3"],
    features=["-lto"],
)

cc_binary(
    name="intSortingBench",
    srcs=[
        "intSortingBench.cpp",
    ],
    copts=["-O3"],
    deps=[
        ":intSorting",
    ],
    features=["-lto"],
)

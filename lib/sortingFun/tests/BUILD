load("@rules_cc//cc:defs.bzl", "cc_test")

cc_test(
    name="intSortingStressTest",
    srcs=[
        "intSortingStressTest.cpp",
    ],
    copts=["-O3"],
    deps=[
        "//gtest:gtest",
        "//lib/sortingFun:intSorting",
    ],
)

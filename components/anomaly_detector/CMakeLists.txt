idf_component_register(
    SRCS "anomaly_detector.c"
    INCLUDE_DIRS "include"
    REQUIRES tinytrain vib_features
)

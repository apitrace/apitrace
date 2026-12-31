install (
    PROGRAMS
        jsondiff.py
        jsonextractimages.py
        leaks.py
        profileshader.py
        retracediff.py
        snapdiff.py
        tracecheck.py
        tracediff.py
        unpickle.py
    DESTINATION ${SCRIPTS_INSTALL_DIR}
)
install (
    FILES
        highlight.py
    DESTINATION ${SCRIPTS_INSTALL_DIR}
)

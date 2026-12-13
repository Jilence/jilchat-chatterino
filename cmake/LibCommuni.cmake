# Patches libcommuni's message parsing at build time (the submodule stays
# untouched): tags become spans into the raw line (scanned by jiltv-core, or
# its C++ twin), and the per-message local timestamp is computed lazily.
set(_src "${LIBCOMMUNI_ROOT_LIB_FOLDER}")
set(_out "${CMAKE_BINARY_DIR}/libcommuni-patched")
set(_patch "${CMAKE_SOURCE_DIR}/cmake/libcommuni")

function(_communi_patch file out)
    file(READ "${file}" text)
    math(EXPR last "${ARGC} - 1")
    foreach(i RANGE 2 ${last} 2)
        math(EXPR j "${i} + 1")
        set(needle "${ARGV${i}}")
        set(replacement "${ARGV${j}}")
        string(FIND "${text}" "${needle}" at)
        if(at EQUAL -1)
            message(FATAL_ERROR "libcommuni patch: '${needle}' not found in ${file}")
        endif()
        string(REPLACE "${needle}" "${replacement}" text "${text}")
    endforeach()
    file(WRITE "${out}.tmp" "${text}")
    configure_file("${out}.tmp" "${out}" COPYONLY)
endfunction()

_communi_patch("${_src}/include/IrcCore/ircmessage_p.h" "${_out}/ircmessage_p.h"
    "#include <IrcTagsRef>"
    "#include <IrcTagsRef>\n#include \"jiltv_core.h\"\n#include <vector>"
    "    static IrcMessageData fromData(const QByteArray& data);"
    "    static IrcMessageData fromData(const QByteArray& data);\n    static IrcMessageData fromDataLegacy(const QByteArray& data);\n    static bool usesRustScanner();\n    bool hasTags() const;\n    QByteArray tagValue(const QByteArray& key) const;\n    QVariantMap tagMap() const;"
    "    QMap<QByteArray, QByteArray> tags;"
    "    QMap<QByteArray, QByteArray> tags;  // legacy parser only\n    std::vector<JiltvIrcTag> tagSpans;  // into content\n    bool spanTags = false;"
    "    QDateTime timeStamp;"
    "    QDateTime timeStamp;  // invalid until set; see createdMs\n    qint64 createdMs = 0;"
)
_communi_patch("${_src}/src/core/ircmessage_p.cpp" "${_out}/ircmessage_p.cpp"
    "timeStamp(QDateTime::currentDateTime())"
    "createdMs(QDateTime::currentMSecsSinceEpoch())"
    "!m_tags.isExplicit() && m_tags.isNull() && !data.tags.isEmpty()"
    "!m_tags.isExplicit() && m_tags.isNull() && data.hasTags()"
    "        QVariantMap tags;\n        QMap<QByteArray, QByteArray>::const_iterator it;\n        for (it = data.tags.constBegin(); it != data.tags.constEnd(); ++it)\n            tags.insert(QString::fromUtf8(it.key()), QString::fromUtf8(it.value()));\n        m_tags = tags;"
    "        m_tags = data.tagMap();"
    "IrcMessageData IrcMessageData::fromData(const QByteArray& data)"
    "IrcMessageData IrcMessageData::fromDataLegacy(const QByteArray& data)"
)
_communi_patch("${_src}/src/core/ircmessage.cpp" "${_out}/ircmessage.cpp"
    "    return d->timeStamp;"
    "    return d->timeStamp.isValid() ? d->timeStamp : QDateTime::fromMSecsSinceEpoch(d->createdMs);"
    "    message->d_ptr->data = md;\n    QByteArray tag = md.tags.value(\"time\");"
    "    QByteArray tag = md.tagValue(\"time\");\n    message->d_ptr->data = std::move(md);"
    "        p->timeStamp = d->timeStamp;"
    "        p->timeStamp = d->timeStamp;\n        p->createdMs = d->createdMs;"
)

get_target_property(_sources Core SOURCES)
list(TRANSFORM _sources REPLACE ".*/src/core/ircmessage_p\\.cpp$" "${_out}/ircmessage_p.cpp")
list(TRANSFORM _sources REPLACE ".*/src/core/ircmessage\\.cpp$" "${_out}/ircmessage.cpp")
list(TRANSFORM _sources REPLACE ".*/include/IrcCore/ircmessage_p\\.h$" "${_out}/ircmessage_p.h")
list(APPEND _sources "${_patch}/ircmessage_fast.cpp" "${_patch}/irc_scan_cpp.hpp")
set_property(TARGET Core PROPERTY SOURCES ${_sources})
# the patched private header must win over the original
target_include_directories(Core BEFORE PRIVATE "${_out}" "${_patch}" "${CMAKE_SOURCE_DIR}/jiltv-core/include")
if(TARGET jiltv::core)
    target_link_libraries(Core PUBLIC jiltv::core)
endif()

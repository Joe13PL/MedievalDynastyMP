# Run at install time (CMakeLists.txt, mdmp_install_doc): copies a document into a package with its links made to work
# there. The resources lie beside the docs folder there; the sources and the plan of the work are not in a package, so
# links to them stay as plain words. tools/package.py checks that no link of a package leads nowhere.
file(READ "${MDMP_DOC_SOURCE}" text)
string(REPLACE "](../server/resources" "](../resources" text "${text}")
if(MDMP_DOC_MARIADB)  # without it the package has neither the connector nor its notes: the links become plain words
  string(REPLACE "](../third_party/mariadb-connector-NOTICE.txt)" "](../mariadb-connector-NOTICE.txt)" text "${text}")
  string(REPLACE "](../third_party/mariadb-connector-LGPL-2.1.txt)" "](../mariadb-connector-LGPL-2.1.txt)" text "${text}")
endif()
string(REGEX REPLACE "\\[([^][]*)\\]\\((roadmap\\.md|plan-v2\\.md|\\.\\./(tools|client|shared|third_party|tests|server)/)[^()]*\\)" "\\1"
       text "${text}")
if(MDMP_DOC_KEEP)  # a document of the tools' package: only these documents are beside it, the other links become words
  set(keep "https?:|#")
  foreach(name IN LISTS MDMP_DOC_KEEP)
    string(REPLACE "." "\\." name "${name}")
    string(APPEND keep "|${name}")
  endforeach()
  string(REGEX REPLACE "\\]\\((${keep})" "]@KEEP@(\\1" text "${text}")
  string(REGEX REPLACE "\\[([^][]*)\\]\\([^()]*\\)" "\\1" text "${text}")
  string(REPLACE "]@KEEP@(" "](" text "${text}")
endif()
file(WRITE "${MDMP_DOC_TARGET}" "${text}")
message(STATUS "Installing: ${MDMP_DOC_TARGET}")

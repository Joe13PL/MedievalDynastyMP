# Run at install time (CMakeLists.txt, mdmp_install_doc): copies a document into a package with its links made to work
# there. The resources lie beside the docs folder there; the sources and the plan of the work are not in a package, so
# links to them stay as plain words. tools/package.py checks that no link of a package leads nowhere.
file(READ "${MDMP_DOC_SOURCE}" text)
string(REPLACE "](../server/resources" "](../resources" text "${text}")
if(MDMP_DOC_MARIADB)  # without it the package has neither the connector nor its notes: the links become plain words
  string(REPLACE "](../third_party/mariadb-connector-NOTICE.txt)" "](../mariadb-connector-NOTICE.txt)" text "${text}")
  string(REPLACE "](../third_party/mariadb-connector-LGPL-2.1.txt)" "](../mariadb-connector-LGPL-2.1.txt)" text "${text}")
endif()
string(REGEX REPLACE "\\[([^][]*)\\]\\((roadmap\\.md|\\.\\./(tools|client|shared|third_party|tests|server)/)[^()]*\\)" "\\1"
       text "${text}")
file(WRITE "${MDMP_DOC_TARGET}" "${text}")
message(STATUS "Installing: ${MDMP_DOC_TARGET}")

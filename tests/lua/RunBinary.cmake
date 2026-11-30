include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/OwnedPaths.cmake")
knurl_require_owned_path("${WORK}" "Runner fixture")
file(MAKE_DIRECTORY "${WORK}")
file(REMOVE "${WORK}/server.log")
function(check_help heading)
  foreach(flag --help -h)
    execute_process(COMMAND ${EMULATOR} "${BINARY}" ${ARGN} "${flag}"
      WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE status
      OUTPUT_VARIABLE output ERROR_VARIABLE errors)
    if(NOT status STREQUAL "0" OR NOT errors STREQUAL "" OR NOT output MATCHES "^${heading}")
      message(FATAL_ERROR "Unexpected help result (${ARGN} ${flag}, ${status})\n${output}${errors}")
    endif()
    if(flag STREQUAL "--help")
      set(expected "${output}")
    elseif(NOT output STREQUAL expected)
      message(FATAL_ERROR "Help output differs for ${ARGN} -h and --help")
    endif()
  endforeach()
  if(ARGC EQUAL 1)
    string(REGEX MATCHALL "(^|\n)Usage:" usages "${expected}")
    list(LENGTH usages usage_count)
    if(NOT usage_count EQUAL 1 OR NOT expected MATCHES "\nOptions:\n" OR
        NOT expected MATCHES "\nActions:\n")
      message(FATAL_ERROR "Expected one usage line and separate option and action lists:\n${expected}")
    endif()
    foreach(row
        "  -a, --action=ACTION  Select an action .default: run."
        "  -h, --help +Display this help"
        "      --version +Print version information"
        "  run .*Run a Lua script"
        "  auth \\[OPTION\\][.][.][.] +Manage authentication state[.] See -a auth --help"
        "  docs +Print the Markdown reference"
        "  source +Print the bundled Lua module sources")
      if(NOT expected MATCHES "\n${row}")
        message(FATAL_ERROR "Missing help entry matching '${row}':\n${expected}")
      endif()
    endforeach()
  else()
    foreach(row "Operations:" "Options:" "-i, --init" "-s, --store=DIRECTORY"
        "-u, --user=USER" "-P, --user-password" "-t, --user-totp"
        "-I, --key-issue" "-R, --key-revoke" "--store alone implies --init"
        "Both require --policy and --key-id." "Both require --policy and --client."
        "-p, --policy=NAME" "Match the name in knurl.auth{name = 'api'}"
        "Match users_id on an external C user backend"
        "Client identifier used as the Basic username."
        "Your label for a Bearer key, such as deployment."
        "knurl -a auth --key-issue --policy=api --key-id=deployment")
      string(FIND "${expected}" "${row}" found)
      if(found EQUAL -1)
        message(FATAL_ERROR "Missing auth help entry '${row}'")
      endif()
    endforeach()
    check_cli("${expected}" ${ARGN})
  endif()
endfunction()

function(check_cli expected)
  execute_process(COMMAND ${EMULATOR} "${BINARY}" ${ARGN}
    WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
  if(NOT status STREQUAL "0" OR NOT errors STREQUAL "" OR NOT output STREQUAL expected)
    message(FATAL_ERROR "Unexpected runner result for ${ARGN} (${status}): ${errors}")
  endif()
endfunction()

function(reject_auth diagnostic)
  execute_process(COMMAND ${EMULATOR} "${BINARY}" -a auth ${ARGN}
    WORKING_DIRECTORY "${WORK}" RESULT_VARIABLE status
    OUTPUT_VARIABLE output ERROR_VARIABLE errors)
  if(NOT status STREQUAL "2" OR NOT output STREQUAL "" OR
      NOT errors MATCHES "^knurl auth: ${diagnostic}")
    message(FATAL_ERROR "Unexpected auth result for ${ARGN} (${status}): ${errors}")
  endif()
endfunction()

if(MODE STREQUAL "normal")
  string(CONCAT heading
    "knurl and libknurl Copyright [(]c[)] 2026 C89 Systems AB https://c89[.]systems\n\n"
    "Usage: knurl \\[OPTION\\] \\[ARGUMENT\\][.][.][.]\n")
  check_help("${heading}")
  set(base_work "${WORK}")
  set(WORK "${WORK}/auth-cli")
  file(REMOVE_RECURSE "${WORK}")
  file(MAKE_DIRECTORY "${WORK}")
  check_help("Usage: knurl -a auth \\[OPTION\\][.][.][.]" -a auth)
  check_help("Usage: knurl -a auth \\[OPTION\\][.][.][.]" --action auth)
  reject_auth("unexpected argument" init legacy-store)
  reject_auth("unexpected argument" --init stray)
  reject_auth("unexpected argument" --key-is)
  reject_auth("unexpected argument" --init=yes)
  reject_auth("--store requires a value" --init --store=)
  reject_auth("--store requires a value" --store --init)
  reject_auth("--store was supplied more than once" -s first --store=second)
  reject_auth("select exactly one operation" -i --prune)
  reject_auth("select one operation" -p api -k pipeline)
  reject_auth("--user is required" -e alice@example.test)
  reject_auth("--key-id is required" -I -p api)
  reject_auth("--rotate does not apply" --client-revoke -p api -c pipeline -r)
  reject_auth("--rotate takes no value" -t -u alice -r=yes)
  if(EXISTS "${WORK}/auth-state" OR EXISTS "${WORK}/legacy-store")
    message(FATAL_ERROR "Auth help or invalid arguments created a store")
  endif()
  check_cli("" -a auth -i)
  check_cli("" --action=auth --prune)
  check_cli("" -a auth -s "alternate store")
  if(NOT EXISTS "${WORK}/auth-state/accounts.json" OR
      NOT EXISTS "${WORK}/alternate store/accounts.json")
    message(FATAL_ERROR "Auth defaults did not initialize the expected stores")
  endif()
  set(WORK "${base_work}")
  set(script [=[
local filename, flag = ...
assert(arg[0] == filename and arg[1] == filename and arg[2] == flag and flag == '-a')
assert(arg[-1]:match('[ /]?knurl$'))
io.write(filename, '\n')
]=])
  foreach(filename myscript auth -script)
    file(WRITE "${WORK}/${filename}" "${script}")
  endforeach()
  check_cli("myscript\n" myscript myscript -a)
  check_cli("auth\n" auth auth -a)
  check_cli("myscript\n" -a run myscript myscript -a)
  check_cli("myscript\n" --action=run myscript myscript -a)
  check_cli("-script\n" -- -script -script -a)
  check_cli("-script\n" --action run -- -script -script -a)

  get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../.." REALPATH)
  file(READ "${root}/docs/knurl.md" manual)
  check_cli("${manual}" -a docs)
  set(sources "")
  set(paths curl/core.lua curl/init.lua knurl/smtp.lua lonejson/init.lua pslog/init.lua)
  set(inputs "${root}/lua/curl-core.lua" "${root}/lua/curl.lua" "${root}/lua/knurl/smtp.lua"
    "${PROVIDERS}/lonejson-lua/lua/lonejson/init.lua" "${PROVIDERS}/pslog-lua/lua/pslog/init.lua")
  foreach(path input IN ZIP_LISTS paths inputs)
    file(READ "${input}" bytes)
    string(APPEND sources "-- ===== ${path} =====\n${bytes}\n")
  endforeach()
  check_cli("${sources}" --action source)
  foreach(action run docs source unknown)
    set(args "")
    if(NOT action STREQUAL "run")
      set(args unexpected)
    endif()
    execute_process(COMMAND ${EMULATOR} "${BINARY}" -a "${action}" ${args}
      RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE errors)
    if(NOT status STREQUAL "2" OR NOT output STREQUAL "" OR NOT errors MATCHES "^Usage:")
      message(FATAL_ERROR "Invalid CLI invocation accepted: ${action} ${args}")
    endif()
  endforeach()
  file(REMOVE_RECURSE "${WORK}/geo-cache")
  file(REMOVE_RECURSE "${WORK}/webdav")
  find_program(gzip gzip REQUIRED)
  foreach(fixture valid-24-4 bad-metadata)
    execute_process(COMMAND "${gzip}" -n -c "${MMDB_FIXTURES}/${fixture}.mmdb"
      OUTPUT_FILE "${WORK}/${fixture}.gz" COMMAND_ERROR_IS_FATAL ANY)
  endforeach()
endif()
execute_process(COMMAND ${EMULATOR} "${HOST}" "${BINARY}" "${SCRIPT}" "${WORK}" "${MODE}" ${EMULATOR}
  RESULT_VARIABLE status OUTPUT_VARIABLE log ERROR_VARIABLE errors)
if(NOT status EQUAL 0)
  message(FATAL_ERROR "knurl application lifecycle failed (${MODE}, ${status})\n${log}${errors}")
endif()
file(READ "${WORK}/server.log" records)
if(NOT log STREQUAL "" OR NOT records MATCHES "Lua before Kore" OR
   NOT records MATCHES "Lua after Kore")
  message(FATAL_ERROR "Unexpected destination or missing direct Lua log records\n${log}${errors}\n${records}")
endif()
if(MODE STREQUAL "normal" AND (NOT records MATCHES "intentional handler error" OR
   NOT records MATCHES "stack traceback:[^\n]*binary[.]lua" OR
   NOT records MATCHES "intentional proxy on_error failure" OR
   NOT records MATCHES "intentional proxy on_exchange failure" OR
   NOT records MATCHES "\"operation\":\"on_error\"" OR
   NOT records MATCHES "\"operation\":\"on_exchange\"" OR
   NOT records MATCHES "http request[^\n]*\"path\":\"/health\"" OR
   NOT records MATCHES "Lua application call[^\n]*\"user\":\"bob\""))
  message(FATAL_ERROR "Missing handler, proxy, access, or application records\n${records}")
endif()
if((MODE STREQUAL "init-failure" AND NOT records MATCHES "intentional initializer failure") OR
   (MODE STREQUAL "stop-failure" AND NOT records MATCHES "intentional cleanup failure"))
  message(FATAL_ERROR "Missing worker failure diagnostics\n${records}")
endif()
if(MODE STREQUAL "hook-timeout")
  string(REGEX MATCHALL "[^\n]*intentional WebSocket close failure[^\n]*" failures "${records}")
  list(LENGTH failures failures_count)
  if(NOT failures_count EQUAL 7 OR NOT records MATCHES "\"operation\":\"on_close\"")
    message(FATAL_ERROR "Missing WebSocket close failure diagnostics\n${records}")
  endif()
endif()

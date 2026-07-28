cmake_minimum_required(VERSION 3.16)
project(ArcFlowBPPSStandalone LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(BPPS_WITH_GUROBI "Build the Gurobi back-end" ON)
option(BPPS_WITH_CPLEX  "Build the CPLEX back-end" OFF)
set(CPLEX_STUDIO_HOME "" CACHE PATH
    "Path to the IBM ILOG CPLEX Studio installation root (e.g. /home/user/ibm/ILOG/CPLEX_Studio2211). Leave empty to enable auto-detection.")

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# Read a variable assignment from ~/.bashrc when it is not in the environment.
function(read_bashrc_var varname out_var)
    set(_bashrc "$ENV{HOME}/.bashrc")
    if(NOT EXISTS "${_bashrc}")
        return()
    endif()

    file(READ "${_bashrc}" _content)

    # Quoted value.
    string(REGEX MATCH
           "(^|\n)[ \t]*(export[ \t]+)?${varname}=\"([^\"]+)\""
           _m "${_content}")
    if(CMAKE_MATCH_3)
        string(STRIP "${CMAKE_MATCH_3}" _val)
        set(${out_var} "${_val}" PARENT_SCOPE)
        return()
    endif()

    # Unquoted value.
    string(REGEX MATCH
           "(^|\n)[ \t]*(export[ \t]+)?${varname}=([^# \t\"\n]+)"
           _m "${_content}")
    if(CMAKE_MATCH_3)
        string(STRIP "${CMAKE_MATCH_3}" _val)
        set(${out_var} "${_val}" PARENT_SCOPE)
        return()
    endif()
endfunction()

set(BPPS_HAVE_GUROBI OFF)
set(BPPS_HAVE_CPLEX OFF)

if(BPPS_WITH_GUROBI)
  if(NOT DEFINED GUROBI_HOME)
    if(DEFINED ENV{GUROBI_HOME})
      set(GUROBI_HOME "$ENV{GUROBI_HOME}")
    else()
      # Check ~/.bashrc before common installation paths.
      read_bashrc_var(GUROBI_HOME _grb_from_bashrc)
      if(_grb_from_bashrc)
        set(GUROBI_HOME "${_grb_from_bashrc}")
        message(STATUS "Gurobi: found GUROBI_HOME in ~/.bashrc : ${GUROBI_HOME}")
      else()
        file(GLOB _grb_roots
             "/opt/gurobi*/linux64"
             "$ENV{HOME}/gurobi*/linux64")
        list(SORT _grb_roots)
        list(REVERSE _grb_roots)
        if(_grb_roots)
          list(GET _grb_roots 0 GUROBI_HOME)
        endif()
      endif()
    endif()
  endif()

  if(GUROBI_HOME AND EXISTS "${GUROBI_HOME}")
    file(GLOB _grb_libs "${GUROBI_HOME}/lib/libgurobi[0-9]*.so")
    list(FILTER _grb_libs EXCLUDE REGEX "_light\\.so$")
    if(_grb_libs)
      list(GET _grb_libs 0 _grb_lib_path)
      get_filename_component(_grb_lib_name "${_grb_lib_path}" NAME_WE)
      string(REGEX REPLACE "^libgurobi" "" GUROBI_VER "${_grb_lib_name}")
      file(GLOB _grb_cpp_wrappers "${GUROBI_HOME}/lib/libgurobi_g++*.a")
      list(SORT _grb_cpp_wrappers)
      list(REVERSE _grb_cpp_wrappers)
      if(_grb_cpp_wrappers)
        list(GET _grb_cpp_wrappers 0 GUROBI_CPP_WRAPPER)
      elseif(EXISTS "${GUROBI_HOME}/lib/libgurobi_c++.a")
        set(GUROBI_CPP_WRAPPER "${GUROBI_HOME}/lib/libgurobi_c++.a")
      endif()

      if(GUROBI_CPP_WRAPPER)
        set(BPPS_HAVE_GUROBI ON)
        message(STATUS "Gurobi root : ${GUROBI_HOME}")
        message(STATUS "Gurobi version tag : ${GUROBI_VER}")
        message(STATUS "Gurobi C++ wrapper : ${GUROBI_CPP_WRAPPER}")
      else()
        message(STATUS "Gurobi core library found, but no usable C++ wrapper library was found. Disabling Gurobi back-end.")
      endif()
    else()
      message(STATUS "Gurobi found at ${GUROBI_HOME}, but libgurobi<ver>.so was not found. Disabling Gurobi back-end.")
    endif()
  else()
    message(STATUS "Gurobi not found. Gurobi back-end disabled.")
  endif()
endif()

if(BPPS_WITH_CPLEX)
  set(_cpx_root_hints "")
  set(_cpx_manual_root OFF)

  if(CPLEX_STUDIO_HOME)
    set(_cpx_manual_root ON)
    list(APPEND _cpx_root_hints "${CPLEX_STUDIO_HOME}")
  elseif(DEFINED ENV{CPLEX_STUDIO_HOME} AND NOT "$ENV{CPLEX_STUDIO_HOME}" STREQUAL "")
    set(CPLEX_STUDIO_HOME "$ENV{CPLEX_STUDIO_HOME}")
    list(APPEND _cpx_root_hints "${CPLEX_STUDIO_HOME}")
  else()
    # Check ~/.bashrc before common installation paths.
    read_bashrc_var(CPLEX_STUDIO_HOME _cpx_from_bashrc)
    if(_cpx_from_bashrc)
      set(CPLEX_STUDIO_HOME "${_cpx_from_bashrc}")
      list(APPEND _cpx_root_hints "${CPLEX_STUDIO_HOME}")
      message(STATUS "CPLEX: found CPLEX_STUDIO_HOME in ~/.bashrc : ${CPLEX_STUDIO_HOME}")
    else()
      file(GLOB _cpx_roots
           "/opt/ibm/ILOG/CPLEX_Studio*"
           "$ENV{HOME}/ibm/ILOG/CPLEX_Studio*"
           "$ENV{HOME}/ILOG/CPLEX_Studio*"
           "$ENV{HOME}/CPLEX_Studio*")
      list(SORT _cpx_roots)
      list(REVERSE _cpx_roots)
      if(_cpx_roots)
        list(GET _cpx_roots 0 CPLEX_STUDIO_HOME)
        list(APPEND _cpx_root_hints "${CPLEX_STUDIO_HOME}")
      endif()
    endif()
  endif()

  if(CPLEX_STUDIO_HOME)
    set(CPLEX_STUDIO_HOME "${CPLEX_STUDIO_HOME}" CACHE PATH
        "Path to the IBM ILOG CPLEX Studio installation root (e.g. /home/user/ibm/ILOG/CPLEX_Studio2211). Leave empty to enable auto-detection."
        FORCE)
  endif()

  if(NOT _cpx_manual_root)
    file(GLOB _cpx_auto_roots
         "/opt/ibm/ILOG/CPLEX_Studio*"
         "$ENV{HOME}/ibm/ILOG/CPLEX_Studio*"
         "$ENV{HOME}/ILOG/CPLEX_Studio*"
         "$ENV{HOME}/CPLEX_Studio*")
    list(SORT _cpx_auto_roots)
    list(REVERSE _cpx_auto_roots)
    list(APPEND _cpx_root_hints ${_cpx_auto_roots})
    list(REMOVE_DUPLICATES _cpx_root_hints)
  endif()

  set(_cpx_include_hints "")
  set(_concert_include_hints "")
  set(_cpx_lib_hints "")
  set(_concert_lib_hints "")

  foreach(_root IN LISTS _cpx_root_hints)
    list(APPEND _cpx_include_hints
         "${_root}/cplex/include"
         "${_root}/include")
    list(APPEND _concert_include_hints
         "${_root}/concert/include"
         "${_root}/include")
    list(APPEND _cpx_lib_hints
         "${_root}/cplex/lib/x86-64_linux/static_pic"
         "${_root}/cplex/lib/x86-64_linux/static_mt"
         "${_root}/cplex/lib/x86-64_linux/pic"
         "${_root}/cplex/lib/x86-64_linux")
    list(APPEND _concert_lib_hints
         "${_root}/concert/lib/x86-64_linux/static_pic"
         "${_root}/concert/lib/x86-64_linux/static_mt"
         "${_root}/concert/lib/x86-64_linux/pic"
         "${_root}/concert/lib/x86-64_linux")
  endforeach()

  find_path(CPLEX_INCLUDE_DIR
            NAMES ilcplex/ilocplex.h
            PATHS ${_cpx_include_hints})
  find_path(CONCERT_INCLUDE_DIR
            NAMES ilconcert/iloenv.h
            PATHS ${_concert_include_hints})

  find_library(CPLEX_LIBRARY
               NAMES cplex libcplex.a
               PATHS ${_cpx_lib_hints})
  find_library(ILOCPLEX_LIBRARY
               NAMES ilocplex libilocplex.a
               PATHS ${_cpx_lib_hints})
  find_library(CONCERT_LIBRARY
               NAMES concert libconcert.a
               PATHS ${_concert_lib_hints})

  if(CPLEX_INCLUDE_DIR AND CONCERT_INCLUDE_DIR AND
     CPLEX_LIBRARY AND ILOCPLEX_LIBRARY AND CONCERT_LIBRARY)
    get_filename_component(CPLEX_DIR "${CPLEX_INCLUDE_DIR}" DIRECTORY)
    get_filename_component(CPLEX_STUDIO_HOME "${CPLEX_DIR}" DIRECTORY)

    set(CPLEX_STUDIO_HOME "${CPLEX_STUDIO_HOME}" CACHE PATH
        "Path to the IBM ILOG CPLEX Studio installation root (e.g. /home/user/ibm/ILOG/CPLEX_Studio2211). Leave empty to enable auto-detection."
        FORCE)

    set(BPPS_HAVE_CPLEX ON)
    message(STATUS "CPLEX Studio root : ${CPLEX_STUDIO_HOME}")
    message(STATUS "CPLEX include dir : ${CPLEX_INCLUDE_DIR}")
    message(STATUS "CPLEX library     : ${CPLEX_LIBRARY}")
    message(STATUS "ILOCPLEX library  : ${ILOCPLEX_LIBRARY}")
    message(STATUS "Concert library   : ${CONCERT_LIBRARY}")
  else()
    if(_cpx_manual_root)
      message(FATAL_ERROR
        "The configured CPLEX_STUDIO_HOME does not point to a valid CPLEX Studio installation:\n"
        "  ${CPLEX_STUDIO_HOME}\n"
        "Please correct CPLEX_STUDIO_HOME and run CMake again.")
    else()
      message(FATAL_ERROR
        "CPLEX was requested (BPPS_WITH_CPLEX=ON), but it was not found automatically.\n"
        "Please set CPLEX_STUDIO_HOME to the CPLEX Studio installation root and run CMake again,\n"
        "or configure with -DBPPS_WITH_CPLEX=OFF.")
    endif()
  endif()
endif()

if(NOT BPPS_HAVE_GUROBI AND NOT BPPS_HAVE_CPLEX)
  message(FATAL_ERROR
    "No solver back-end is available.\n"
    "Install Gurobi and/or CPLEX, or configure one of:\n"
    "  -DGUROBI_HOME=/path/to/gurobi/linux64\n"
    "  -DCPLEX_STUDIO_HOME=/path/to/CPLEX_Studio")
endif()

add_executable(bpps
    src/main.cpp
    src/instance.cpp
    src/arcflow.cpp
    src/natural.cpp
    src/solver.cpp)

target_include_directories(bpps PRIVATE src)

if(BPPS_HAVE_GUROBI)
  target_sources(bpps PRIVATE src/solver_gurobi.cpp)
  target_compile_definitions(bpps PRIVATE BPPS_HAVE_GUROBI=1)
  target_include_directories(bpps PRIVATE "${GUROBI_HOME}/include")
  target_link_directories(bpps PRIVATE "${GUROBI_HOME}/lib")
  target_link_libraries(bpps PRIVATE "${GUROBI_CPP_WRAPPER}" gurobi${GUROBI_VER})
endif()

if(BPPS_HAVE_CPLEX)
  target_sources(bpps PRIVATE src/solver_cplex.cpp)
  target_compile_definitions(bpps PRIVATE BPPS_HAVE_CPLEX=1 IL_STD)
  target_include_directories(bpps PRIVATE
    "${CPLEX_INCLUDE_DIR}"
    "${CONCERT_INCLUDE_DIR}")
  target_link_libraries(bpps PRIVATE
    "${CONCERT_LIBRARY}"
    "${ILOCPLEX_LIBRARY}"
    "${CPLEX_LIBRARY}"
    m pthread dl)
endif()

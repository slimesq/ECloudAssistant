cmake_minimum_required(VERSION 3.25)

if(NOT EXISTS "${config_path}")
    get_filename_component(config_dir "${config_path}" DIRECTORY)
    file(MAKE_DIRECTORY "${config_dir}")
    file(COPY_FILE "${config_template}" "${config_path}")
endif()

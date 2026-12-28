# Set up a macOS bundle target with a Liquid Glass icon (.icon -> Assets.car + .icns),
# falling back to the checked-in .icns when Xcode 26+ actool is unavailable.
function(MacOSIcon dir icon target)
    set(_icon_bundle "${dir}/${icon}.icon")
    set(_fallback_icns "${dir}/${icon}.icns")

    if(CMAKE_GENERATOR MATCHES "Xcode")
        set(_files "${_icon_bundle}")
    else()
        find_program(ACTOOL_EXE actool
            HINTS /Applications/Xcode.app/Contents/Developer/usr/bin
            DOC "Path to the Apple asset catalog compiler"
        )
        set(_xcode_version 0.0)
        if(ACTOOL_EXE)
            execute_process(
                COMMAND xcodebuild -version
                OUTPUT_VARIABLE _xcode_out
                ERROR_QUIET
                OUTPUT_STRIP_TRAILING_WHITESPACE
            )
            if(_xcode_out MATCHES "Xcode ([0-9]+\\.[0-9]+)")
                set(_xcode_version "${CMAKE_MATCH_1}")
            endif()
        endif()

        if(ACTOOL_EXE AND _xcode_version VERSION_GREATER_EQUAL 26.0 AND EXISTS "${_icon_bundle}")
            set(_out_dir "${CMAKE_CURRENT_BINARY_DIR}/macos_icon")
            set(_out_car "${_out_dir}/Assets.car")
            set(_out_icns "${_out_dir}/${icon}.icns")
            set(_min_target "${CMAKE_OSX_DEPLOYMENT_TARGET}")
            if(NOT _min_target)
                set(_min_target "$ENV{MACOSX_DEPLOYMENT_TARGET}")
            endif()
            if(NOT _min_target)
                set(_min_target "13.0")
            endif()

            file(GLOB_RECURSE _icon_inputs CONFIGURE_DEPENDS "${_icon_bundle}/*")
            add_custom_command(
                OUTPUT "${_out_car}" "${_out_icns}"
                COMMAND ${CMAKE_COMMAND} -E make_directory "${_out_dir}"
                COMMAND "${ACTOOL_EXE}" "${_icon_bundle}"
                    --compile "${_out_dir}"
                    --output-format human-readable-text
                    --platform macosx
                    --target-device mac
                    --minimum-deployment-target "${_min_target}"
                    --app-icon "${icon}"
                    --enable-on-demand-resources NO
                    --output-partial-info-plist /dev/null
                DEPENDS ${_icon_inputs}
                COMMENT "Compiling macOS Liquid Glass icon (${icon}.icon)"
                VERBATIM
            )
            set(_files "${_out_car}" "${_out_icns}")
        else()
            message(WARNING "Xcode 26+ actool not available (found Xcode ${_xcode_version}); falling back to ${icon}.icns.")
            set(_files "${_fallback_icns}")
        endif()
    endif()

    set_source_files_properties(${_files} PROPERTIES
        MACOSX_PACKAGE_LOCATION Resources
        XCODE_FILE_ATTRIBUTES CodeSignOnCopy
    )
    target_sources(${target} PRIVATE ${_files})
    set_target_properties(${target} PROPERTIES
        XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME ${icon}
        MACOSX_BUNDLE_ICON_FILE ${icon}
    )
endfunction()

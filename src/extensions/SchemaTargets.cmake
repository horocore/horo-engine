add_library(HoroExtensionSchema STATIC
    extensions/host/ExtensionCapabilityAdmission.cpp
    extensions/manifest/ScriptExportDescriptor.cpp
    extensions/manifest/ScriptExportDescriptorValidationSupport.cpp
    extensions/manifest/ScriptExportDescriptorTypeValidation.cpp
    extensions/manifest/ScriptExportDescriptorFunctionValidation.cpp
    extensions/manifest/ScriptExportDescriptorCanonical.cpp
    extensions/manifest/ScriptExportDescriptorCompatibility.cpp
    extensions/registry/ExtensionErrors.cpp
    extensions/registry/ScriptExportDescriptorErrors.cpp)
add_library(HoroEngine::ExtensionSchema ALIAS HoroExtensionSchema)
target_compile_features(HoroExtensionSchema PUBLIC cxx_std_20)
target_link_libraries(HoroExtensionSchema PUBLIC HoroEngine::Foundation)

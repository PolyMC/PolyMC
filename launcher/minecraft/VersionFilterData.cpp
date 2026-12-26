#include "VersionFilterData.h"
#include "ParseUtils.h"

using namespace Qt::StringLiterals;

VersionFilterData g_version_filter_data = VersionFilterData();

VersionFilterData::VersionFilterData()
{
    // 1.3.*
    const auto fml_libs_1_3 = QList<FMLlib>{
        {u"argo-2.25.jar"_s, u"bb672829fde76cb163004752b86b0484bd0a7f4b"_s},
        {u"guava-12.0.1.jar"_s, u"b8e78b9af7bf45900e14c6f958486b6ca682195f"_s},
        {u"asm-all-4.0.jar"_s, u"98308890597acb64047f7e896638e0d98753ae82"_s}};

    fmlLibsMapping[u"1.3.2"_s] = fml_libs_1_3;

    // 1.4.*
    const auto fml_libs_1_4 = QList<FMLlib>{
        {u"argo-2.25.jar"_s, u"bb672829fde76cb163004752b86b0484bd0a7f4b"_s},
        {u"guava-12.0.1.jar"_s, u"b8e78b9af7bf45900e14c6f958486b6ca682195f"_s},
        {u"asm-all-4.0.jar"_s, u"98308890597acb64047f7e896638e0d98753ae82"_s},
        {u"bcprov-jdk15on-147.jar"_s,
         u"b6f5d9926b0afbde9f4dbe3db88c5247be7794bb"_s}};

    fmlLibsMapping[u"1.4"_s] = fml_libs_1_4;
    fmlLibsMapping[u"1.4.1"_s] = fml_libs_1_4;
    fmlLibsMapping[u"1.4.2"_s] = fml_libs_1_4;
    fmlLibsMapping[u"1.4.3"_s] = fml_libs_1_4;
    fmlLibsMapping[u"1.4.4"_s] = fml_libs_1_4;
    fmlLibsMapping[u"1.4.5"_s] = fml_libs_1_4;
    fmlLibsMapping[u"1.4.6"_s] = fml_libs_1_4;
    fmlLibsMapping[u"1.4.7"_s] = fml_libs_1_4;

    // 1.5
    fmlLibsMapping[u"1.5"_s] = QList<FMLlib>{
        {u"argo-small-3.2.jar"_s,
         u"58912ea2858d168c50781f956fa5b59f0f7c6b51"_s},
        {u"guava-14.0-rc3.jar"_s,
         u"931ae21fa8014c3ce686aaa621eae565fefb1a6a"_s},
        {u"asm-all-4.1.jar"_s, u"054986e962b88d8660ae4566475658469595ef58"_s},
        {u"bcprov-jdk15on-148.jar"_s,
         u"960dea7c9181ba0b17e8bab0c06a43f0a5f04e65"_s},
        {u"deobfuscation_data_1.5.zip"_s,
         u"5f7c142d53776f16304c0bbe10542014abad6af8"_s},
        {u"scala-library.jar"_s,
         u"458d046151ad179c85429ed7420ffb1eaf6ddf85"_s}};

    // 1.5.1
    fmlLibsMapping[u"1.5.1"_s] = QList<FMLlib>{
        {u"argo-small-3.2.jar"_s,
         u"58912ea2858d168c50781f956fa5b59f0f7c6b51"_s},
        {u"guava-14.0-rc3.jar"_s,
         u"931ae21fa8014c3ce686aaa621eae565fefb1a6a"_s},
        {u"asm-all-4.1.jar"_s, u"054986e962b88d8660ae4566475658469595ef58"_s},
        {u"bcprov-jdk15on-148.jar"_s,
         u"960dea7c9181ba0b17e8bab0c06a43f0a5f04e65"_s},
        {u"deobfuscation_data_1.5.1.zip"_s,
         u"22e221a0d89516c1f721d6cab056a7e37471d0a6"_s},
        {u"scala-library.jar"_s,
         u"458d046151ad179c85429ed7420ffb1eaf6ddf85"_s}};

    // 1.5.2
    fmlLibsMapping[u"1.5.2"_s] = QList<FMLlib>{
        {u"argo-small-3.2.jar"_s,
         u"58912ea2858d168c50781f956fa5b59f0f7c6b51"_s},
        {u"guava-14.0-rc3.jar"_s,
         u"931ae21fa8014c3ce686aaa621eae565fefb1a6a"_s},
        {u"asm-all-4.1.jar"_s, u"054986e962b88d8660ae4566475658469595ef58"_s},
        {u"bcprov-jdk15on-148.jar"_s,
         u"960dea7c9181ba0b17e8bab0c06a43f0a5f04e65"_s},
        {u"deobfuscation_data_1.5.2.zip"_s,
         u"446e55cd986582c70fcf12cb27bc00114c5adfd9"_s},
        {u"scala-library.jar"_s,
         u"458d046151ad179c85429ed7420ffb1eaf6ddf85"_s}};

    // don't use installers for those.
    forgeInstallerBlacklist = QSet<QString>({u"1.5.2"_s});

    // FIXME: remove, used for deciding when core mods should display
    legacyCutoffDate = timeFromS3Time(u"2013-06-25T15:08:56+02:00"_s);
    lwjglWhitelist = QSet<QString>{
        u"net.java.jinput:jinput"_s,     u"net.java.jinput:jinput-platform"_s,
        u"net.java.jutils:jutils"_s,     u"org.lwjgl.lwjgl:lwjgl"_s,
        u"org.lwjgl.lwjgl:lwjgl_util"_s, u"org.lwjgl.lwjgl:lwjgl-platform"_s};

    java8BeginsDate = timeFromS3Time(u"2017-03-30T09:32:19+00:00"_s);
    java16BeginsDate = timeFromS3Time(u"2021-05-12T11:19:15+00:00"_s);
    java17BeginsDate = timeFromS3Time(u"2021-11-16T17:04:48+00:00"_s);
}

allprojects {
    repositories {
        google()
        mavenCentral()
    }
}

val newBuildDir: Directory =
    rootProject.layout.buildDirectory
        .dir("../../build")
        .get()
rootProject.layout.buildDirectory.value(newBuildDir)

subprojects {
    val newSubprojectBuildDir: Directory = newBuildDir.dir(project.name)
    project.layout.buildDirectory.value(newSubprojectBuildDir)
    if (project.name != "app") {
        afterEvaluate {
            extensions.findByName("android")?.let { ext ->
                var applied = false
                try {
                    ext.javaClass.getMethod("compileSdkVersion", Int::class.javaPrimitiveType).invoke(ext, 36)
                    applied = true
                } catch (_: Exception) {}
                if (!applied) {
                    try {
                        ext.javaClass.getMethod("setCompileSdk", Integer::class.java).invoke(ext, 36)
                        applied = true
                    } catch (_: Exception) {}
                }
                if (applied) {
                    println("[VivoBuild] Forced compileSdk=36 on :${project.name}")
                }
            }
        }
    }
}
subprojects {
    project.evaluationDependsOn(":app")
}

tasks.register<Delete>("clean") {
    delete(rootProject.layout.buildDirectory)
}

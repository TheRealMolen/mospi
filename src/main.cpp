// gcc -o triangle_rpi4 triangle_rpi4.c -ldrm -lgbm -lEGL -lGLESv2 -I/usr/include/libdrm -I/usr/include/GLES2
// super simple stand-alone example of using DRM/GBM+EGL without X11 on the pi4

#include <xf86drm.h>
#include <xf86drmMode.h>
#include <gbm.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>

// The following code related to DRM/GBM was adapted from the following sources:
// https://github.com/eyelash/tutorials/blob/master/drm-gbm.c
// and
// https://www.raspberrypi.org/forums/viewtopic.php?t=243707#p1499181
//
// I am not the original author of this code, I have only modified it.

int device;
drmModeModeInfo mode;
struct gbm_device *gbmDevice;
struct gbm_surface *gbmSurface;
drmModeCrtc *crtc;
uint32_t connectorId;
static const char *eglGetErrorStr(); // moved to bottom

static drmModeConnector *getConnector(drmModeRes *resources)
{
    for (int i = 0; i < resources->count_connectors; i++)
    {
        drmModeConnector *connector = drmModeGetConnector(device, resources->connectors[i]);
        if (connector->connection == DRM_MODE_CONNECTED)
        {
            return connector;
        }
        drmModeFreeConnector(connector);
    }

    return NULL;
}

static drmModeEncoder *findEncoder(drmModeConnector *connector)
{
    if (connector->encoder_id)
    {
        return drmModeGetEncoder(device, connector->encoder_id);
    }
    return NULL;
}

static int matchConfigToVisual(EGLDisplay display, EGLint visualId, EGLConfig *configs, int count)
{
    EGLint id;
    for (int i = 0; i < count; ++i)
    {
        if (!eglGetConfigAttrib(display, configs[i], EGL_NATIVE_VISUAL_ID, &id))
            continue;
        if (id == visualId)
            return i;
    }
    return -1;
}

static struct gbm_bo *previousBo = NULL;
static uint32_t previousFb;

static void gbmSwapBuffers(EGLDisplay *display, EGLSurface *surface)
{
    eglSwapBuffers(*display, *surface);
    struct gbm_bo *bo = gbm_surface_lock_front_buffer(gbmSurface);
    uint32_t handle = gbm_bo_get_handle(bo).u32;
    uint32_t pitch = gbm_bo_get_stride(bo);
    uint32_t fb;
    drmModeAddFB(device, mode.hdisplay, mode.vdisplay, 24, 32, pitch, handle, &fb);
    drmModeSetCrtc(device, crtc->crtc_id, fb, 0, 0, &connectorId, 1, &mode);

    if (previousBo)
    {
        drmModeRmFB(device, previousFb);
        gbm_surface_release_buffer(gbmSurface, previousBo);
    }
    previousBo = bo;
    previousFb = fb;
}

// The following code was adopted from
// https://github.com/matusnovak/rpi-opengl-without-x/blob/master/triangle.c
// and is licensed under the Unlicense.
static const EGLint configAttribs[] = {
    EGL_RED_SIZE, 8,
    EGL_GREEN_SIZE, 8,
    EGL_BLUE_SIZE, 8,
    EGL_DEPTH_SIZE, 8,
    EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
    EGL_NONE};

static const EGLint contextAttribs[] = {
    EGL_CONTEXT_CLIENT_VERSION, 2,
    EGL_NONE};

// The following array holds vec3 data of
// three vertex positions
static const GLfloat vertices[] = {
//    -1.0f, -1.0f,  0.0f, 
//     1.0f, -1.0f,  0.0f,
//     0.0f,  1.0f,  0.0f,
     100.0f,  0.0f,  0.0f, 
     0.0f,    0.0f,  0.0f,
     0.0f,  100.0f,  0.0f,
};

// The following are GLSL shaders for rendering a triangle on the screen
static const char *vertexShaderCode = R"eof(
    #version 130

    uniform vec3 scale = vec3(1.0,1.0,1.0);
    uniform vec3 screenTranslate = vec3(0.0,0.0,0.0);
    uniform vec3 worldTranslate = vec3(0.0,0.0,0.0);
    attribute vec3 pos;
    void main()
    {
	gl_Position = vec4((scale * (pos + worldTranslate)) + screenTranslate, 1.0);
    }
)eof";

static const char *fragmentShaderCode = R"eof(
    uniform vec4 color;
    void main()
    { 
	gl_FragColor = vec4(color);
    }
)eof";


drmModeRes* initCard(const char* devicePath)
{
    device = open(devicePath, O_RDWR | O_CLOEXEC);
    
    drmModeRes *resources = drmModeGetResources(device);
    if (resources)
    {
	printf("Using card device '%s'\n", devicePath);
    }
    else
    {
	printf("Card '%s' doesn't have DRM resources\n", devicePath);
	
	close(device);
	device = -1;
    }

    return resources;
}

void dumpModes(drmModeConnector* connector)
{
    printf("%d available modes:...\n", connector->count_modes);
    for (int m=0; m<connector->count_modes; ++m)
	printf("   %02d: resolution: %ix%ix%i\n",
		m,
		connector->modes[m].hdisplay,
		connector->modes[m].vdisplay,
		connector->modes[m].vrefresh);
}

static bool initModeAndCrtc()
{
    // we have to try card0 and card1 to see which is valid. fopen will work on both, so...
    drmModeRes *resources = initCard("/dev/dri/card0");
    if (!resources)
	resources = initCard("/dev/dri/card1");

    if (!resources)
    {
	fprintf(stderr, "unable to find a card supporting DRM. exiting\n");
	return false;
    }
    
    drmModeConnector *connector = getConnector(resources);
    if (connector == NULL)
    {
        fprintf(stderr, "Unable to get connector\n");
        drmModeFreeResources(resources);
        return false;
    }
    //dumpModes(connector);

    connectorId = connector->connector_id;

    // modes[0] seems to be the full res, highest fps
    mode = connector->modes[0];
    printf("chosen resolution: %ix%i\n", mode.hdisplay, mode.vdisplay);

    drmModeEncoder *encoder = findEncoder(connector);
    if (encoder == NULL)
    {
        fprintf(stderr, "Unable to get encoder\n");
        drmModeFreeConnector(connector);
        drmModeFreeResources(resources);
        return false;
    }

    crtc = drmModeGetCrtc(device, encoder->crtc_id);

    drmModeFreeEncoder(encoder);
    drmModeFreeConnector(connector);
    drmModeFreeResources(resources);

    return true;
}

static bool chooseEglConfig(EGLDisplay display, EGLConfig* outChosen)
{
    EGLint totalConfigCount;
    eglGetConfigs(display, NULL, 0, &totalConfigCount);
    EGLConfig *configs = (EGLConfig*) malloc(totalConfigCount * sizeof(EGLConfig));

    EGLint numConfigs;
    if (!eglChooseConfig(display, configAttribs, configs, totalConfigCount, &numConfigs))
    {
        fprintf(stderr, "Failed to get EGL configs! Error: %s\n",
                eglGetErrorStr());
	
	free(configs);
        return false;
    }

    // I am not exactly sure why the EGL config must match the GBM format.
    // But it works!
    int configIndex = matchConfigToVisual(display, GBM_FORMAT_XRGB8888, configs, numConfigs);
    if (configIndex < 0)
    {
        fprintf(stderr, "Failed to find matching EGL config! Error: %s\n",
                eglGetErrorStr());

	free(configs);
        return false;
    }

    *outChosen = configs[configIndex];
    free(configs);

    return true;
}

static void gbmShutdown()
{
    // set the previous crtc
    drmModeSetCrtc(device, crtc->crtc_id, crtc->buffer_id, crtc->x, crtc->y, &connectorId, 1, &crtc->mode);
    drmModeFreeCrtc(crtc);

    if (previousBo)
    {
        drmModeRmFB(device, previousFb);
        gbm_surface_release_buffer(gbmSurface, previousBo);
    }

    gbm_surface_destroy(gbmSurface);
    gbm_device_destroy(gbmDevice);
}



GLuint compileShader(GLenum shaderType, const char* source)
{
    GLuint shader = glCreateShader(shaderType);
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);

    GLint success = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (success == GL_TRUE)
	return shader;

    GLint logLength = -1;
    glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &logLength);
    if (logLength <= 0)
    {
	fprintf(stderr, "%s shader failed to compile but we know not why", shaderType == GL_VERTEX_SHADER ? "vert" : "frag"); 
	return shader;
    }

    char* logBuf = (char*)malloc(logLength);
    *logBuf = 0;
    glGetShaderInfoLog(shader, logLength, NULL, logBuf);
    fprintf(stderr, "%s shader failed to compile:\n%s\n--------------\n", shaderType == GL_VERTEX_SHADER ? "vert" : "frag", logBuf);
    free(logBuf);

    return shader;
}


int main()
{
    if (!initModeAndCrtc())
	return EXIT_FAILURE;

    const int width = mode.hdisplay;
    const int height = mode.vdisplay;

    gbmDevice = gbm_create_device(device);
    gbmSurface = gbm_surface_create(gbmDevice, width, height, GBM_FORMAT_XRGB8888, GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING);
    
    EGLDisplay display = eglGetDisplay(gbmDevice);
    int major, minor;
    if (eglInitialize(display, &major, &minor) == EGL_FALSE)
    {
        fprintf(stderr, "Failed to get EGL version! Error: %s\n", eglGetErrorStr());
        eglTerminate(display);
        gbmShutdown();
        return EXIT_FAILURE;
    }

    if (eglBindAPI(EGL_OPENGL_API) == EGL_FALSE)
    {
        fprintf(stderr, "Failed to bind opengl API to EGL display. Error: %s\n", eglGetErrorStr());
        eglTerminate(display);
        gbmShutdown();
        return EXIT_FAILURE;
    }

    printf("Initialized EGL version: %d.%d\n", major, minor);
    
    EGLConfig config;
    if (!chooseEglConfig(display, &config))
    {
        eglTerminate(display);
        gbm_surface_destroy(gbmSurface);
        gbm_device_destroy(gbmDevice);
	return EXIT_FAILURE;
    }

    EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttribs);
    if (context == EGL_NO_CONTEXT)
    {
        fprintf(stderr, "Failed to create EGL context! Error: %s\n",
                eglGetErrorStr());
        eglTerminate(display);
        gbmShutdown();
        return EXIT_FAILURE;
    }

    EGLSurface surface = eglCreateWindowSurface(display, config, gbmSurface, NULL);
    if (surface == EGL_NO_SURFACE)
    {
        fprintf(stderr, "Failed to create EGL surface! Error: %s\n",
                eglGetErrorStr());
        eglDestroyContext(display, context);
        eglTerminate(display);
        gbmShutdown();
        return EXIT_FAILURE;
    }

    eglMakeCurrent(display, surface, surface, context);

    glViewport(0, 0, width, height);

    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    // Create a shader program
    GLuint program = glCreateProgram();
    {
	glUseProgram(program);
	GLuint vert = compileShader(GL_VERTEX_SHADER, vertexShaderCode);
	GLuint frag = compileShader(GL_FRAGMENT_SHADER, fragmentShaderCode);
	glAttachShader(program, frag);
	glAttachShader(program, vert);
	glLinkProgram(program);
	glUseProgram(program);
    }
    // Get vertex attribute and uniform locations
    const GLint posLoc = glGetAttribLocation(program, "pos");
    const GLint colorLoc = glGetUniformLocation(program, "color");
    const GLint scaleLoc = glGetUniformLocation(program, "scale");
    const GLint scrXlateLoc = glGetUniformLocation(program, "screenTranslate");
    const GLint wrldXlateLoc = glGetUniformLocation(program, "worldTranslate");

    printf("shader uniforms: col=%d, scale=%d, scrXlate=%d, wrldXlate=%d\n", colorLoc, scaleLoc, scrXlateLoc, wrldXlateLoc);

    glUniform3f(scaleLoc, 2.f / float(width), -2.f / float(height), 1.f);
    glUniform3f(scrXlateLoc, -1.f, 1.f, 0.f);
    //glUniform3f(scaleLoc, 1.f, 1.f, 1.f);
   // glUniform3f(translateLoc, 0.f, 0.f, 0.f);

    // Create Vertex Buffer Object
    GLuint vbo;
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, 9 * sizeof(float), vertices, GL_STATIC_DRAW);

    auto drawScene = [&]()
    {
	glEnableVertexAttribArray(posLoc);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glVertexAttribPointer(posLoc, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float),
		(void *)0);

	glUniform3f(wrldXlateLoc, 0.f, 0.f, 0.f);
	glDrawArrays(GL_TRIANGLES, 0, 3);

	glUniform3f(wrldXlateLoc, 800.f, 0.f, 0.f);
	glDrawArrays(GL_TRIANGLES, 0, 3);

	glUniform3f(wrldXlateLoc, 200.f, 500.f, 0.f);
	glDrawArrays(GL_TRIANGLES, 0, 3);
    };

    for (int i=0; i<30; ++i)
    {
	glUniform4f(colorLoc, 1.0, 1.0f, 0.5, 1.0);
	drawScene();
	gbmSwapBuffers(&display, &surface);
    }

    for (int i=0; i<30; ++i)
    {
	glUniform4f(colorLoc, 0.1f, 0.8, 0.5, 1.0);
	drawScene();
	gbmSwapBuffers(&display, &surface);
    }

    for (int i=0; i<30; ++i)
    {
   	glUniform4f(colorLoc, 0.9f, 0.7, 0.1, 1.0);
	drawScene();
	gbmSwapBuffers(&display, &surface);
    }



    // Cleanup
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);
    gbmShutdown();

    close(device);
    return EXIT_SUCCESS;
}


// Get the EGL error back as a string. Useful for debugging.
static const char *eglGetErrorStr()
{
    switch (eglGetError())
    {
    case EGL_SUCCESS:
        return "The last function succeeded without error.";
    case EGL_NOT_INITIALIZED:
        return "EGL is not initialized, or could not be initialized, for the "
               "specified EGL display connection.";
    case EGL_BAD_ACCESS:
        return "EGL cannot access a requested resource (for example a context "
               "is bound in another thread).";
    case EGL_BAD_ALLOC:
        return "EGL failed to allocate resources for the requested operation.";
    case EGL_BAD_ATTRIBUTE:
        return "An unrecognized attribute or attribute value was passed in the "
               "attribute list.";
    case EGL_BAD_CONTEXT:
        return "An EGLContext argument does not name a valid EGL rendering "
               "context.";
    case EGL_BAD_CONFIG:
        return "An EGLConfig argument does not name a valid EGL frame buffer "
               "configuration.";
    case EGL_BAD_CURRENT_SURFACE:
        return "The current surface of the calling thread is a window, pixel "
               "buffer or pixmap that is no longer valid.";
    case EGL_BAD_DISPLAY:
        return "An EGLDisplay argument does not name a valid EGL display "
               "connection.";
    case EGL_BAD_SURFACE:
        return "An EGLSurface argument does not name a valid surface (window, "
               "pixel buffer or pixmap) configured for GL rendering.";
    case EGL_BAD_MATCH:
        return "Arguments are inconsistent (for example, a valid context "
               "requires buffers not supplied by a valid surface).";
    case EGL_BAD_PARAMETER:
        return "One or more argument values are invalid.";
    case EGL_BAD_NATIVE_PIXMAP:
        return "A NativePixmapType argument does not refer to a valid native "
               "pixmap.";
    case EGL_BAD_NATIVE_WINDOW:
        return "A NativeWindowType argument does not refer to a valid native "
               "window.";
    case EGL_CONTEXT_LOST:
        return "A power management event has occurred. The application must "
               "destroy all contexts and reinitialise OpenGL ES state and "
               "objects to continue rendering.";
    default:
        break;
    }
    return "Unknown error!";
}


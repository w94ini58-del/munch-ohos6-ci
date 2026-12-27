/* r122: libGLESv3 (Huawei HM_GPU backend) returns its input enum as the
 * "string" when no GL context/backend exists (glGetString(GL_VERSION) -> 0x1f02),
 * which crashes rsvg SetUpGpuContext in strlen().  Override glGetString[ i] to
 * behave as the GL spec requires without a current context (NULL) so the
 * failed-EGL path can unwind instead of SIGSEGV. */
typedef unsigned int GLenum;
const unsigned char *glGetString(GLenum name) { (void)name; return (const unsigned char *)0; }
const unsigned char *glGetStringi(GLenum name, unsigned int index) { (void)name; (void)index; return (const unsigned char *)0; }

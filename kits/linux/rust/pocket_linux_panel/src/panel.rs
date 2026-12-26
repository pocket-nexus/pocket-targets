// SPDX-License-Identifier: MIT
//! A KMS output drawn by the GPU: GBM and EGL on the KMS card, GLES 2 through
//! `pocket-gles2`. **The EGL context, the GBM surface and the CRTC live as long
//! as the `Panel`; `attach()` makes a renderer and a display on them for one
//! runtime**, so a program that ends one runtime and boots another keeps the
//! last frame of the first on the panel until the first frame of the second.
//! A frame's page flip is awaited when the next frame is ready to flip, so the
//! GPU works on one frame while the program prepares the next: a frame that
//! takes the GPU 20 ms costs 20 ms, not two refreshes.
//! The overlay is the CRTC's cursor plane: moving it is one ioctl, and the
//! picture under it is neither drawn nor sent again.
//!
//! The EGL, GBM and page-flip code is adapted from PocketJS's RG DS Plus
//! program (programs/rg-ds-plus/src/gpu.rs, MIT).
use drm::{
    buffer::{Buffer, DrmFourcc, Handle as BufferHandle},
    control::{connector, crtc, dumbbuffer::DumbBuffer, framebuffer, Device as ControlDevice, Event, Mode, PageFlipFlags},
    Device,
};
use pocket_drivers::*;
use pocket_gles::{ContextAccess, TargetConfig, Viewport};
use std::{
    cell::RefCell,
    ffi::{c_char, c_int, c_void},
    fs::{File, OpenOptions},
    io,
    os::fd::{AsFd, AsRawFd, BorrowedFd},
    path::{Path, PathBuf},
    ptr,
    rc::Rc,
    time::Duration,
};

#[allow(non_camel_case_types)]
mod ffi {
    use super::*;
    pub type EGLDisplay = *mut c_void;
    pub type EGLConfig = *mut c_void;
    pub type EGLContext = *mut c_void;
    pub type EGLSurface = *mut c_void;
    pub type EGLint = i32;
    pub type EGLBoolean = u32;
    pub enum gbm_device {}
    pub enum gbm_surface {}
    pub enum gbm_bo {}
    pub const EGL_NONE: EGLint = 0x3038;
    pub const EGL_SURFACE_TYPE: EGLint = 0x3033;
    pub const EGL_WINDOW_BIT: EGLint = 0x0004;
    pub const EGL_RENDERABLE_TYPE: EGLint = 0x3040;
    pub const EGL_OPENGL_ES2_BIT: EGLint = 0x0004;
    pub const EGL_RED_SIZE: EGLint = 0x3024;
    pub const EGL_GREEN_SIZE: EGLint = 0x3023;
    pub const EGL_BLUE_SIZE: EGLint = 0x3022;
    pub const EGL_ALPHA_SIZE: EGLint = 0x3021;
    pub const EGL_NATIVE_VISUAL_ID: EGLint = 0x302e;
    pub const EGL_CONTEXT_CLIENT_VERSION: EGLint = 0x3098;
    pub const EGL_OPENGL_ES_API: u32 = 0x30a0;
    pub const EGL_PLATFORM_GBM_KHR: u32 = 0x31d7;
    pub const GBM_FORMAT_XRGB8888: u32 = u32::from_le_bytes(*b"XR24");
    pub const GBM_BO_USE_SCANOUT: u32 = 1 << 0;
    pub const GBM_BO_USE_RENDERING: u32 = 1 << 2;
    pub type GetPlatformDisplay =
        unsafe extern "C" fn(u32, *mut c_void, *const isize) -> EGLDisplay;
    pub type CreatePlatformWindowSurface =
        unsafe extern "C" fn(EGLDisplay, EGLConfig, *mut c_void, *const isize) -> EGLSurface;
    #[link(name = "EGL")]
    unsafe extern "C" {
        pub fn eglGetProcAddress(name: *const c_char) -> *mut c_void;
        pub fn eglInitialize(d: EGLDisplay, major: *mut EGLint, minor: *mut EGLint) -> EGLBoolean;
        pub fn eglBindAPI(api: u32) -> EGLBoolean;
        pub fn eglChooseConfig(
            d: EGLDisplay,
            attributes: *const EGLint,
            configs: *mut EGLConfig,
            size: EGLint,
            count: *mut EGLint,
        ) -> EGLBoolean;
        pub fn eglGetConfigAttrib(
            d: EGLDisplay,
            config: EGLConfig,
            attribute: EGLint,
            value: *mut EGLint,
        ) -> EGLBoolean;
        pub fn eglCreateContext(
            d: EGLDisplay,
            config: EGLConfig,
            share: EGLContext,
            attributes: *const EGLint,
        ) -> EGLContext;
        pub fn eglCreateWindowSurface(
            d: EGLDisplay,
            config: EGLConfig,
            window: *mut c_void,
            attributes: *const EGLint,
        ) -> EGLSurface;
        pub fn eglMakeCurrent(
            d: EGLDisplay,
            draw: EGLSurface,
            read: EGLSurface,
            context: EGLContext,
        ) -> EGLBoolean;
        pub fn eglGetCurrentContext() -> EGLContext;
        pub fn eglSwapBuffers(d: EGLDisplay, surface: EGLSurface) -> EGLBoolean;
        pub fn eglSwapInterval(d: EGLDisplay, interval: EGLint) -> EGLBoolean;
        pub fn eglDestroySurface(d: EGLDisplay, surface: EGLSurface) -> EGLBoolean;
        pub fn eglDestroyContext(d: EGLDisplay, context: EGLContext) -> EGLBoolean;
        pub fn eglTerminate(d: EGLDisplay) -> EGLBoolean;
        pub fn eglGetError() -> EGLint;
    }
    #[link(name = "gbm")]
    unsafe extern "C" {
        pub fn gbm_create_device(fd: c_int) -> *mut gbm_device;
        pub fn gbm_device_destroy(device: *mut gbm_device);
        pub fn gbm_surface_create(
            device: *mut gbm_device,
            width: u32,
            height: u32,
            format: u32,
            flags: u32,
        ) -> *mut gbm_surface;
        pub fn gbm_surface_destroy(surface: *mut gbm_surface);
        pub fn gbm_surface_lock_front_buffer(surface: *mut gbm_surface) -> *mut gbm_bo;
        pub fn gbm_surface_release_buffer(surface: *mut gbm_surface, bo: *mut gbm_bo);
        /// `union gbm_bo_handle` is eight bytes, returned in a register.
        pub fn gbm_bo_get_handle(bo: *mut gbm_bo) -> u64;
        pub fn gbm_bo_get_stride(bo: *mut gbm_bo) -> u32;
    }
    // pocket-gles declares the other gl* entry points without a library.
    #[link(name = "GLESv2")]
    unsafe extern "C" {
        pub fn glReadPixels(
            x: i32,
            y: i32,
            width: i32,
            height: i32,
            format: u32,
            kind: u32,
            pixels: *mut c_void,
        );
    }
    pub const GL_RGBA: u32 = 0x1908;
    pub const GL_UNSIGNED_BYTE: u32 = 0x1401;
}
use ffi::*;

fn egl_error(what: &str) -> io::Error {
    io::Error::other(format!("{what}: EGL error {:#x}", unsafe { eglGetError() }))
}

struct Card(File);
impl AsFd for Card {
    fn as_fd(&self) -> BorrowedFd<'_> {
        self.0.as_fd()
    }
}
impl Device for Card {}
impl ControlDevice for Card {}

/// A GBM front buffer as KMS sees it.
struct Scanout {
    size: [u32; 2],
    pitch: u32,
    handle: BufferHandle,
}
impl Buffer for Scanout {
    fn size(&self) -> (u32, u32) {
        (self.size[0], self.size[1])
    }
    fn format(&self) -> DrmFourcc {
        DrmFourcc::Xrgb8888
    }
    fn pitch(&self) -> u32 {
        self.pitch
    }
    fn handle(&self) -> BufferHandle {
        self.handle
    }
}

/// The renderer's view of EGL.
pub struct Context {
    display: EGLDisplay,
    context: EGLContext,
    surface: EGLSurface,
}
// The renderer calls these on the program's one thread; the handles outlive it.
unsafe impl ContextAccess for Context {
    type NativeTarget = ();
    fn ensure_current(&mut self) -> Result<(), RenderError> {
        if unsafe { eglGetCurrentContext() } == self.context || unsafe { eglMakeCurrent(self.display, self.surface, self.surface, self.context) } == 1 {
            Ok(())
        } else {
            Err(RenderError::Failed)
        }
    }
    fn bind_target(&mut self, _: &()) -> Result<(), RenderError> {
        self.ensure_current()
    }
}

type Driver = pocket_gles2::Renderer<Context>;

struct State {
    card: Card,
    device: *mut gbm_device,
    display: EGLDisplay,
    context: EGLContext,
    gbm: *mut gbm_surface,
    surface: EGLSurface,
    size: [u32; 2],
    connector: connector::Handle,
    crtc: crtc::Handle,
    mode: Mode,
    old: crtc::Info,
    /// KMS framebuffers for the GBM buffers seen so far (the surface cycles a few).
    framebuffers: Vec<(*mut gbm_bo, framebuffer::Handle)>,
    front: Option<*mut gbm_bo>,
    pending: Option<*mut gbm_bo>,
    /// The first frame sets the CRTC and produces no flip event.
    flip_expected: bool,
    capture: Option<PathBuf>,
    /// The overlay's faces shown so far, and the one on the plane.
    faces: Vec<(usize, DumbBuffer)>,
    face: Option<usize>,
}

impl State {
    fn framebuffer(&mut self, bo: *mut gbm_bo) -> io::Result<framebuffer::Handle> {
        if let Some((_, fb)) = self.framebuffers.iter().find(|(b, _)| *b == bo) {
            return Ok(*fb);
        }
        let raw = unsafe { gbm_bo_get_handle(bo) } as u32;
        let handle = drm::control::from_u32::<BufferHandle>(raw).ok_or_else(|| io::Error::other("GBM buffer has no KMS handle"))?;
        let fb = self.card.add_framebuffer(&Scanout { size: self.size, pitch: unsafe { gbm_bo_get_stride(bo) }, handle }, 24, 32)?;
        self.framebuffers.push((bo, fb));
        Ok(fb)
    }
    fn present(&mut self) -> io::Result<()> {
        if let Some(path) = self.capture.take() {
            if let Err(error) = capture(&path, self.size) {
                eprintln!("panel: {}: {error}", path.display());
            }
        }
        if unsafe { eglSwapBuffers(self.display, self.surface) } != 1 {
            return Err(egl_error("eglSwapBuffers"));
        }
        let bo = unsafe { gbm_surface_lock_front_buffer(self.gbm) };
        if bo.is_null() {
            return Err(io::Error::other("gbm_surface_lock_front_buffer returned no buffer"));
        }
        let fb = self.framebuffer(bo)?;
        self.complete()?;
        if self.front.is_none() {
            self.card.set_crtc(self.crtc, Some(fb), (0, 0), &[self.connector], Some(self.mode))?;
            self.flip_expected = false;
        } else {
            self.card.page_flip(self.crtc, fb, PageFlipFlags::EVENT, None)?;
            self.flip_expected = true;
        }
        self.pending = Some(bo);
        Ok(())
    }
    fn complete(&mut self) -> io::Result<()> {
        while self.flip_expected {
            let mut descriptor = libc::pollfd { fd: self.card.0.as_raw_fd(), events: libc::POLLIN, revents: 0 };
            let ready = unsafe { libc::poll(&mut descriptor, 1, FLIP_TIMEOUT.as_millis() as i32) };
            if ready < 0 {
                let error = io::Error::last_os_error();
                if error.kind() == io::ErrorKind::Interrupted {
                    continue;
                }
                return Err(error);
            }
            if ready == 0 {
                return Err(io::Error::new(io::ErrorKind::TimedOut, "page flip did not complete"));
            }
            if self.card.receive_events()?.any(|event| matches!(event, Event::PageFlip(_))) {
                self.flip_expected = false;
            }
        }
        if let Some(bo) = self.pending.take() {
            if let Some(old) = self.front.replace(bo) {
                unsafe { gbm_surface_release_buffer(self.gbm, old) };
            }
        }
        Ok(())
    }
}

const FLIP_TIMEOUT: Duration = Duration::from_secs(5);

/// The frame about to go to the panel as a binary PPM. The cursor plane is
/// not part of it.
fn capture(path: &Path, size: [u32; 2]) -> io::Result<()> {
    let [w, h] = size.map(|n| n as usize);
    let mut pixels = vec![0u8; w * h * 4];
    unsafe { glReadPixels(0, 0, w as i32, h as i32, GL_RGBA, GL_UNSIGNED_BYTE, pixels.as_mut_ptr().cast()) };
    let mut out = format!("P6\n{w} {h}\n255\n").into_bytes();
    for row in pixels.chunks_exact(w * 4).rev() {
        out.extend(row.chunks_exact(4).flat_map(|p| [p[0], p[1], p[2]]));
    }
    let staged = path.with_extension("new");
    std::fs::write(&staged, out)?;
    std::fs::rename(staged, path)
}

impl Drop for State {
    fn drop(&mut self) {
        let _ = self.complete();
        #[allow(deprecated)]
        let _ = self.card.set_cursor(self.crtc, None::<&DumbBuffer>);
        for (_, face) in std::mem::take(&mut self.faces) {
            let _ = self.card.destroy_dumb_buffer(face);
        }
        if self.card.set_crtc(self.crtc, self.old.framebuffer(), self.old.position(), &[self.connector], self.old.mode()).is_err() {
            let _ = self.card.set_crtc(self.crtc, None, (0, 0), &[], None);
        }
        for (_, fb) in &self.framebuffers {
            let _ = self.card.destroy_framebuffer(*fb);
        }
        unsafe {
            eglMakeCurrent(self.display, ptr::null_mut(), ptr::null_mut(), ptr::null_mut());
            for bo in [self.front, self.pending].into_iter().flatten() {
                gbm_surface_release_buffer(self.gbm, bo);
            }
            eglDestroySurface(self.display, self.surface);
            gbm_surface_destroy(self.gbm);
            eglDestroyContext(self.display, self.context);
            eglTerminate(self.display);
            gbm_device_destroy(self.device);
        }
    }
}

/// The panel, for the life of the program.
pub struct Panel {
    state: Rc<RefCell<State>>,
}

impl Panel {
    /// The connected mode of `connector` (`HDMI-A-1`) whose size is `size`.
    pub fn open(card: &Path, connector: &str, size: [u32; 2]) -> io::Result<Self> {
        let card = Card(OpenOptions::new().read(true).write(true).open(card)?);
        let output = pocket_linux_drm::select_output(&card, size, Some(connector), &[])?;
        let old = card.get_crtc(output.crtc)?;
        let device = unsafe { gbm_create_device(card.0.as_raw_fd()) };
        if device.is_null() {
            return Err(io::Error::other("gbm_create_device failed"));
        }
        // Nothing below outlives the program, which exits on an error here.
        let get_display = unsafe { eglGetProcAddress(c"eglGetPlatformDisplayEXT".as_ptr()) };
        if get_display.is_null() {
            return Err(io::Error::other("EGL lacks eglGetPlatformDisplayEXT"));
        }
        let get_display: GetPlatformDisplay = unsafe { std::mem::transmute::<*mut c_void, GetPlatformDisplay>(get_display) };
        let display = unsafe { get_display(EGL_PLATFORM_GBM_KHR, device.cast(), ptr::null()) };
        let (mut major, mut minor) = (0, 0);
        if display.is_null() || unsafe { eglInitialize(display, &mut major, &mut minor) } != 1 {
            return Err(egl_error("EGL on GBM"));
        }
        unsafe { eglBindAPI(EGL_OPENGL_ES_API) };
        // A window config whose native visual is the scanout format.
        #[rustfmt::skip]
        let attributes = [
            EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 0, EGL_NONE,
        ];
        let mut configs = [ptr::null_mut(); 64];
        let mut count = 0;
        unsafe { eglChooseConfig(display, attributes.as_ptr(), configs.as_mut_ptr(), 64, &mut count) };
        let config = configs[..count.max(0) as usize].iter().copied().find(|config| {
            let mut visual = 0;
            unsafe { eglGetConfigAttrib(display, *config, EGL_NATIVE_VISUAL_ID, &mut visual) == 1 && visual as u32 == GBM_FORMAT_XRGB8888 }
        });
        let config = config.ok_or_else(|| egl_error("no EGL window config with the XRGB8888 visual"))?;
        let version = [EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE];
        let context = unsafe { eglCreateContext(display, config, ptr::null_mut(), version.as_ptr()) };
        if context.is_null() {
            return Err(egl_error("eglCreateContext"));
        }
        let gbm = unsafe { gbm_surface_create(device, size[0], size[1], GBM_FORMAT_XRGB8888, GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING) };
        if gbm.is_null() {
            return Err(io::Error::other("gbm_surface_create failed"));
        }
        let create = unsafe { eglGetProcAddress(c"eglCreatePlatformWindowSurfaceEXT".as_ptr()) };
        let surface = unsafe {
            if create.is_null() {
                eglCreateWindowSurface(display, config, gbm.cast(), ptr::null())
            } else {
                std::mem::transmute::<*mut c_void, CreatePlatformWindowSurface>(create)(display, config, gbm.cast(), ptr::null())
            }
        };
        if surface.is_null() || unsafe { eglMakeCurrent(display, surface, surface, context) } != 1 {
            return Err(egl_error("the EGL window surface"));
        }
        unsafe { eglSwapInterval(display, 0) };
        eprintln!("panel: {connector} at {}x{} {} Hz, EGL {major}.{minor}", size[0], size[1], output.mode.vrefresh());
        Ok(Self {
            state: Rc::new(RefCell::new(State {
                card,
                device,
                display,
                context,
                gbm,
                surface,
                size,
                connector: output.connector,
                crtc: output.crtc,
                mode: output.mode,
                old,
                framebuffers: Vec::new(),
                front: None,
                pending: None,
                flip_expected: false,
                capture: None,
                faces: Vec::new(),
                face: None,
            })),
        })
    }
    /// A renderer and a display in `role` for one runtime. Drop both before the
    /// next pair is made.
    pub fn attach(&self, role: DisplayRole) -> io::Result<(Renderer, Display)> {
        let state = self.state.borrow();
        let (display, context, surface, size) = (state.display, state.context, state.surface, state.size);
        let mut driver = Driver::new(Context { display, context, surface }).map_err(|e| io::Error::other(format!("GLES renderer: {e:?}")))?;
        // The swap follows on this context and nothing reads the target back later.
        driver.set_swap_synchronized(true);
        let target = driver
            .register_target(TargetConfig::new((), size, Viewport::new(0, 0, size[0], size[1]), PixelFormat::Rgba8888))
            .map_err(|e| io::Error::other(format!("GLES target: {e:?}")))?;
        let driver = Rc::new(RefCell::new(driver));
        Ok((
            Renderer { driver: driver.clone(), _state: self.state.clone() },
            Display { driver, state: self.state.clone(), target, role, sequence: 0 },
        ))
    }
    /// The next frame presented is also written to `path`.
    pub fn capture(&self, path: PathBuf) {
        self.state.borrow_mut().capture = Some(path);
    }
    /// Shows the overlay with its top left corner at `at` (panel pixels), `px`
    /// square. `paint(face)` returns its premultiplied ARGB pixels, called once
    /// per face. Without a first frame on the panel this does nothing.
    pub fn show_overlay(&self, at: [f32; 2], px: u32, face: usize, paint: impl Fn(usize) -> Vec<u32>) -> io::Result<()> {
        let mut state = self.state.borrow_mut();
        // The cursor needs the CRTC the first frame sets.
        if state.front.is_none() {
            return Ok(());
        }
        let crtc = state.crtc;
        if !state.faces.iter().any(|(id, _)| *id == face) {
            let mut buffer = state.card.create_dumb_buffer((px, px), DrmFourcc::Argb8888, 32)?;
            let pitch = buffer.pitch() as usize;
            let mut map = state.card.map_dumb_buffer(&mut buffer)?;
            for (row, pixels) in map.chunks_exact_mut(pitch).zip(paint(face).chunks_exact(px as usize)) {
                for (bytes, pixel) in row.chunks_exact_mut(4).zip(pixels) {
                    bytes.copy_from_slice(&pixel.to_le_bytes());
                }
            }
            drop(map);
            state.faces.push((face, buffer));
        }
        #[allow(deprecated)]
        {
            state.card.move_cursor(crtc, (at[0].round() as i32, at[1].round() as i32))?;
            if state.face != Some(face) {
                let buffer = state.faces.iter().find(|(id, _)| *id == face).map(|(_, buffer)| buffer);
                state.card.set_cursor(crtc, buffer)?;
                state.face = Some(face);
            }
        }
        Ok(())
    }
    /// Whether a frame has reached the panel.
    pub fn lit(&self) -> bool {
        self.state.borrow().front.is_some()
    }
}

/// Both holders declare `driver` before the state: fields drop in order, so
/// the GLES objects go while the EGL context still exists.
pub struct Renderer {
    driver: Rc<RefCell<Driver>>,
    _state: Rc<RefCell<State>>,
}
impl pocket_drivers::Renderer for Renderer {
    type Submission = pocket_gles::Submission;
    fn descriptor(&self) -> RendererDescriptor {
        pocket_drivers::Renderer::descriptor(&*self.driver.borrow())
    }
    fn render(&mut self, frame: &mut FrameInput<'_>) -> Result<Self::Submission, RenderError> {
        self.driver.borrow_mut().render(frame)
    }
    fn wait(&mut self, token: &Self::Submission) -> Result<(), RenderError> {
        self.driver.borrow_mut().wait(token)
    }
    fn retire(&mut self, token: Self::Submission) {
        self.driver.borrow_mut().retire(token);
    }
}

pub struct Display {
    driver: Rc<RefCell<Driver>>,
    state: Rc<RefCell<State>>,
    target: u64,
    role: DisplayRole,
    sequence: u64,
}
impl DisplayOutput for Display {
    type Token = u64;
    fn descriptor(&self) -> DisplayDescriptor {
        let [w, h] = self.state.borrow().size;
        let mut d = DisplayDescriptor::new(self.role, w, h, PixelFormat::Rgba8888, w as usize * 4, TargetOwnership::DeviceOwned);
        d.double_buffered = true;
        d.vsync = VsyncSource::Display;
        d
    }
    fn acquire(&mut self, region: Rect) -> Result<Target<'_>, DisplayError> {
        let [w, h] = self.state.borrow().size;
        if region != Rect::new(0, 0, w, h) {
            return Err(DisplayError::InvalidTarget);
        }
        self.driver.borrow().target(self.target).map(Target::DeviceOwned).map_err(|_| DisplayError::Failed)
    }
    fn flush(&mut self, _: &[Rect]) -> Result<u64, DisplayError> {
        self.state.borrow_mut().present().map_err(|e| {
            eprintln!("panel: present: {e}");
            DisplayError::Failed
        })?;
        self.sequence += 1;
        Ok(self.sequence)
    }
    /// The target is EGL's, which hands out another buffer: nothing to wait for.
    fn wait(&mut self, token: u64) -> Result<(), DisplayError> {
        (token == self.sequence).then_some(()).ok_or(DisplayError::InvalidTarget)
    }
    fn vsync(&mut self) -> VsyncSource {
        VsyncSource::Display
    }
}

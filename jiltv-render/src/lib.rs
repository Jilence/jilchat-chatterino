//! JilTV chat renderer: one shared wgpu device, a surface per chat view and
//! instanced quads (solid fills, glyph masks, atlas images, JilTV
//! decorations). The C++ side owns layout, atlas packing and caching; this
//! crate owns the GPU objects. Called from the Qt GUI thread only.

use std::ffi::c_void;
use std::num::{NonZeroIsize, NonZeroU32};
use std::ptr::NonNull;
use std::sync::Mutex;

use bytemuck::{Pod, Zeroable};

#[repr(C)]
#[derive(Clone, Copy, Pod, Zeroable)]
pub struct JrInstance {
    pub rect: [f32; 4],
    pub uv: [u16; 4],
    pub color: [u8; 4],
    pub meta: u32,
}

#[repr(C)]
#[derive(Clone, Copy, Pod, Zeroable)]
pub struct JrBatch {
    pub first: u32,
    pub count: u32,
    pub blend: u32,
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct JrInfo {
    pub backend: u32,
    pub max_texture: u32,
    pub adapter_name: [u8; 64],
}

pub const JR_TEX_GLYPHS: u32 = 0;
pub const JR_TEX_IMAGES: u32 = 1;
pub const JR_TEX_FRAMES: u32 = 2;
pub const JR_TEX_STATICS: u32 = 3;
pub const JR_TEX_LUTS: u32 = 4;

pub const JR_WINDOW_WIN32: u32 = 0;
pub const JR_WINDOW_APPKIT: u32 = 1;
pub const JR_WINDOW_XLIB: u32 = 2;
pub const JR_WINDOW_WAYLAND: u32 = 3;

const INITIAL_SIDE: u32 = 512;
const IMAGE_SIDE: u32 = 4096;
const STATICS_SIDE: u32 = 1024;
const LUT_WIDTH: u32 = 1024;
const LUT_ROWS: u32 = 256;
const PARAM_WIDTH: u64 = 512;
const MAX_JOBS: u64 = 256;
const IMAGE_FORMAT: wgpu::TextureFormat = wgpu::TextureFormat::Bgra8Unorm;

struct Buffers {
    instances: wgpu::Buffer,
    instance_capacity: u64,
    clips: wgpu::Buffer,
    clip_capacity: u64,
}

struct Gpu {
    instance: wgpu::Instance,
    adapter: wgpu::Adapter,
    device: wgpu::Device,
    queue: wgpu::Queue,
    textures: [wgpu::Texture; 5],
    params: wgpu::Buffer,
    uniforms: wgpu::Buffer,
    sampler: wgpu::Sampler,
    layout: wgpu::BindGroupLayout,
    module: wgpu::ShaderModule,
    pipeline_layout: wgpu::PipelineLayout,
    pipelines: Vec<(wgpu::TextureFormat, u32, wgpu::RenderPipeline)>,
    buffers: Buffers,
    bind_group: Option<wgpu::BindGroup>,
    failed: bool,
    dual: bool,
}

fn shader_source(dual: bool) -> String {
    let source = include_str!("chat.wgsl");
    let cut = |s: &str, begin: &str, end: &str| -> String {
        match (s.find(begin), s.find(end)) {
            (Some(a), Some(b)) => format!("{}{}", &s[..a], &s[b + end.len()..]),
            _ => s.to_string(),
        }
    };
    if dual {
        format!("enable dual_source_blending;\n{}", cut(source, "//SINGLE_BEGIN", "//SINGLE_END"))
    } else {
        cut(source, "//DUAL_BEGIN", "//DUAL_END")
    }
}

pub struct JrSurface {
    surface: wgpu::Surface<'static>,
    config: wgpu::SurfaceConfiguration,
    configured: bool,
}

static GPU: Mutex<Option<Gpu>> = Mutex::new(None);
static FAILED: Mutex<bool> = Mutex::new(false);

fn env_backends() -> wgpu::Backends {
    match std::env::var("JILCHAT_WGPU_BACKEND").as_deref() {
        Ok("vulkan") => wgpu::Backends::VULKAN,
        Ok("dx12") => wgpu::Backends::DX12,
        Ok("metal") => wgpu::Backends::METAL,
        _ => {
            if cfg!(windows) {
                wgpu::Backends::DX12
            } else if cfg!(target_vendor = "apple") {
                wgpu::Backends::METAL
            } else {
                wgpu::Backends::VULKAN
            }
        }
    }
}

fn texture(device: &wgpu::Device, label: &str, w: u32, h: u32, format: wgpu::TextureFormat) -> wgpu::Texture {
    device.create_texture(&wgpu::TextureDescriptor {
        label: Some(label),
        size: wgpu::Extent3d { width: w, height: h, depth_or_array_layers: 1 },
        mip_level_count: 1,
        sample_count: 1,
        dimension: wgpu::TextureDimension::D2,
        format,
        usage: wgpu::TextureUsages::TEXTURE_BINDING | wgpu::TextureUsages::COPY_DST | wgpu::TextureUsages::COPY_SRC,
        view_formats: &[],
        texture_binding_view_dimension: None,
    })
}

fn texture_like(device: &wgpu::Device, old: &wgpu::Texture, w: u32, h: u32) -> wgpu::Texture {
    texture(device, "atlas", w, h, old.format())
}

fn storage(device: &wgpu::Device, label: &str, size: u64, usage: wgpu::BufferUsages) -> wgpu::Buffer {
    device.create_buffer(&wgpu::BufferDescriptor {
        label: Some(label),
        size,
        usage: usage | wgpu::BufferUsages::COPY_DST,
        mapped_at_creation: false,
    })
}

impl Gpu {
    fn create() -> Option<Gpu> {
        let mut desc = wgpu::InstanceDescriptor::new_without_display_handle();
        desc.backends = env_backends();
        desc.flags = wgpu::InstanceFlags::empty();
        // fxc: no dxc runtime and its worker threads for one small shader
        desc.backend_options.dx12.shader_compiler = wgpu::Dx12Compiler::Fxc;
        let instance = wgpu::Instance::new(desc);
        let adapter = pollster::block_on(instance.request_adapter(&wgpu::RequestAdapterOptions {
            power_preference: wgpu::PowerPreference::None,
            force_fallback_adapter: false,
            compatible_surface: None,
            apply_limit_buckets: false,
        }))
        .ok()?;
        let limits = wgpu::Limits {
            max_texture_dimension_2d: IMAGE_SIDE,
            ..wgpu::Limits::downlevel_defaults()
        }
        .using_resolution(adapter.limits());
        // dx12 sizes its shader visible descriptor heap from this (1m by
        // default, ~32 mib); the chat pass binds a handful of views
        let limits = wgpu::Limits { max_non_sampler_bindings: 4096, ..limits };
        if adapter.limits().max_texture_dimension_2d < IMAGE_SIDE {
            return None;
        }
        let (device, queue) = pollster::block_on(adapter.request_device(&wgpu::DeviceDescriptor {
            label: Some("jiltv-render"),
            required_features: adapter.features() & wgpu::Features::DUAL_SOURCE_BLENDING,
            required_limits: limits,
            memory_hints: wgpu::MemoryHints::Manual { suballocated_device_memory_block_size: 4 << 20..16 << 20 },
            ..Default::default()
        }))
        .ok()?;
        device.on_uncaptured_error(std::sync::Arc::new(|e| {
            eprintln!("jiltv-render: {e}");
            *FAILED.lock().unwrap() = true;
        }));

        // atlases start small and grow on the gpu (jr_texture_resize):
        // gpu allocations count towards the process commit on windows
        let textures = [
            texture(&device, "glyphs", INITIAL_SIDE, INITIAL_SIDE, wgpu::TextureFormat::Rgba8Unorm),
            texture(&device, "images", INITIAL_SIDE, INITIAL_SIDE, IMAGE_FORMAT),
            texture(&device, "frames", INITIAL_SIDE, INITIAL_SIDE, IMAGE_FORMAT),
            texture(&device, "statics", STATICS_SIDE, STATICS_SIDE, wgpu::TextureFormat::Rgba8Unorm),
            texture(&device, "luts", LUT_WIDTH, LUT_ROWS, wgpu::TextureFormat::Rgba8Unorm),
        ];
        let params = storage(&device, "params", PARAM_WIDTH * 16 * MAX_JOBS, wgpu::BufferUsages::STORAGE);
        let uniforms = storage(&device, "frame", 16, wgpu::BufferUsages::UNIFORM);
        let sampler = device.create_sampler(&wgpu::SamplerDescriptor {
            label: Some("smooth"),
            mag_filter: wgpu::FilterMode::Linear,
            min_filter: wgpu::FilterMode::Linear,
            ..Default::default()
        });
        let tex_entry = |binding| wgpu::BindGroupLayoutEntry {
            binding,
            visibility: wgpu::ShaderStages::FRAGMENT,
            ty: wgpu::BindingType::Texture {
                sample_type: wgpu::TextureSampleType::Float { filterable: true },
                view_dimension: wgpu::TextureViewDimension::D2,
                multisampled: false,
            },
            count: None,
        };
        let storage_entry = |binding| wgpu::BindGroupLayoutEntry {
            binding,
            visibility: wgpu::ShaderStages::FRAGMENT,
            ty: wgpu::BindingType::Buffer {
                ty: wgpu::BufferBindingType::Storage { read_only: true },
                has_dynamic_offset: false,
                min_binding_size: None,
            },
            count: None,
        };
        let layout = device.create_bind_group_layout(&wgpu::BindGroupLayoutDescriptor {
            label: Some("chat"),
            entries: &[
                wgpu::BindGroupLayoutEntry {
                    binding: 0,
                    visibility: wgpu::ShaderStages::VERTEX_FRAGMENT,
                    ty: wgpu::BindingType::Buffer {
                        ty: wgpu::BufferBindingType::Uniform,
                        has_dynamic_offset: false,
                        min_binding_size: None,
                    },
                    count: None,
                },
                tex_entry(1),
                tex_entry(2),
                tex_entry(3),
                tex_entry(4),
                tex_entry(5),
                storage_entry(6),
                storage_entry(7),
                wgpu::BindGroupLayoutEntry {
                    binding: 8,
                    visibility: wgpu::ShaderStages::FRAGMENT,
                    ty: wgpu::BindingType::Sampler(wgpu::SamplerBindingType::Filtering),
                    count: None,
                },
            ],
        });
        let dual = device.features().contains(wgpu::Features::DUAL_SOURCE_BLENDING);
        let module = device.create_shader_module(wgpu::ShaderModuleDescriptor {
            label: Some("chat"),
            source: wgpu::ShaderSource::Wgsl(shader_source(dual).into()),
        });
        let pipeline_layout = device.create_pipeline_layout(&wgpu::PipelineLayoutDescriptor {
            label: Some("chat"),
            bind_group_layouts: &[Some(&layout)],
            immediate_size: 0,
        });
        let buffers = Buffers {
            instances: storage(&device, "instances", 64 * 1024, wgpu::BufferUsages::VERTEX),
            instance_capacity: 64 * 1024,
            clips: storage(&device, "clips", 4096, wgpu::BufferUsages::STORAGE),
            clip_capacity: 4096,
        };
        Some(Gpu {
            instance,
            adapter,
            device,
            queue,
            textures,
            params,
            uniforms,
            sampler,
            layout,
            module,
            pipeline_layout,
            pipelines: Vec::new(),
            buffers,
            bind_group: None,
            failed: false,
            dual,
        })
    }

    fn pipeline(&mut self, format: wgpu::TextureFormat, blend: u32) -> &wgpu::RenderPipeline {
        if let Some(i) = self.pipelines.iter().position(|(f, b, _)| *f == format && *b == blend) {
            return &self.pipelines[i].2;
        }
        // 0 source-over, 1 destination-out (also clear with coverage);
        // with dual source the second output carries per-channel coverage
        let (dst_color, dst_alpha) = if self.dual {
            (wgpu::BlendFactor::OneMinusSrc1, wgpu::BlendFactor::OneMinusSrc1Alpha)
        } else {
            (wgpu::BlendFactor::OneMinusSrcAlpha, wgpu::BlendFactor::OneMinusSrcAlpha)
        };
        let src = if blend == 1 { wgpu::BlendFactor::Zero } else { wgpu::BlendFactor::One };
        let color = wgpu::BlendComponent { src_factor: src, dst_factor: dst_color, operation: wgpu::BlendOperation::Add };
        let alpha = wgpu::BlendComponent { src_factor: src, dst_factor: dst_alpha, operation: wgpu::BlendOperation::Add };
        let attributes = wgpu::vertex_attr_array![
            0 => Float32x4,
            1 => Uint16x4,
            2 => Unorm8x4,
            3 => Uint32
        ];
        let pipeline = self.device.create_render_pipeline(&wgpu::RenderPipelineDescriptor {
            label: Some("chat"),
            layout: Some(&self.pipeline_layout),
            vertex: wgpu::VertexState {
                module: &self.module,
                entry_point: Some("vs"),
                compilation_options: Default::default(),
                buffers: &[Some(wgpu::VertexBufferLayout {
                    array_stride: std::mem::size_of::<JrInstance>() as u64,
                    step_mode: wgpu::VertexStepMode::Instance,
                    attributes: &attributes,
                })],
            },
            primitive: wgpu::PrimitiveState {
                topology: wgpu::PrimitiveTopology::TriangleStrip,
                ..Default::default()
            },
            depth_stencil: None,
            multisample: Default::default(),
            fragment: Some(wgpu::FragmentState {
                module: &self.module,
                entry_point: Some("fs"),
                compilation_options: Default::default(),
                targets: &[Some(wgpu::ColorTargetState {
                    format,
                    blend: Some(wgpu::BlendState { color, alpha }),
                    write_mask: wgpu::ColorWrites::ALL,
                })],
            }),
            multiview_mask: None,
            cache: None,
        });
        self.pipelines.push((format, blend, pipeline));
        &self.pipelines.last().unwrap().2
    }

    fn reserve(&mut self, instance_bytes: u64, clip_bytes: u64) {
        let mut changed = self.bind_group.is_none();
        if instance_bytes > self.buffers.instance_capacity {
            let cap = instance_bytes.next_power_of_two();
            self.buffers.instances = storage(&self.device, "instances", cap, wgpu::BufferUsages::VERTEX);
            self.buffers.instance_capacity = cap;
        }
        if clip_bytes > self.buffers.clip_capacity {
            let cap = clip_bytes.next_power_of_two();
            self.buffers.clips = storage(&self.device, "clips", cap, wgpu::BufferUsages::STORAGE);
            self.buffers.clip_capacity = cap;
            changed = true;
        }
        if changed {
            let views: Vec<wgpu::TextureView> =
                self.textures.iter().map(|t| t.create_view(&Default::default())).collect();
            self.bind_group = Some(self.device.create_bind_group(&wgpu::BindGroupDescriptor {
                label: Some("chat"),
                layout: &self.layout,
                entries: &[
                    wgpu::BindGroupEntry { binding: 0, resource: self.uniforms.as_entire_binding() },
                    wgpu::BindGroupEntry { binding: 1, resource: wgpu::BindingResource::TextureView(&views[0]) },
                    wgpu::BindGroupEntry { binding: 2, resource: wgpu::BindingResource::TextureView(&views[1]) },
                    wgpu::BindGroupEntry { binding: 3, resource: wgpu::BindingResource::TextureView(&views[2]) },
                    wgpu::BindGroupEntry { binding: 4, resource: wgpu::BindingResource::TextureView(&views[3]) },
                    wgpu::BindGroupEntry { binding: 5, resource: wgpu::BindingResource::TextureView(&views[4]) },
                    wgpu::BindGroupEntry { binding: 6, resource: self.params.as_entire_binding() },
                    wgpu::BindGroupEntry { binding: 7, resource: self.buffers.clips.as_entire_binding() },
                    wgpu::BindGroupEntry { binding: 8, resource: wgpu::BindingResource::Sampler(&self.sampler) },
                ],
            }));
        }
    }

    #[allow(clippy::too_many_arguments)]
    fn encode(
        &mut self,
        view: &wgpu::TextureView,
        format: wgpu::TextureFormat,
        size: (u32, u32),
        instances: &[JrInstance],
        batches: &[JrBatch],
        clips: &[[f32; 4]],
        clear: [f32; 4],
        encoder: &mut wgpu::CommandEncoder,
    ) {
        let instance_bytes: &[u8] = bytemuck::cast_slice(instances);
        // clip 0 means unclipped; keep the binding non-empty
        let mut clip_data: Vec<[f32; 4]> = Vec::with_capacity(clips.len() + 1);
        clip_data.push([0.0; 4]);
        clip_data.extend_from_slice(clips);
        let clip_bytes: &[u8] = bytemuck::cast_slice(&clip_data);
        self.reserve(instance_bytes.len() as u64, clip_bytes.len() as u64);
        if !instance_bytes.is_empty() {
            self.queue.write_buffer(&self.buffers.instances, 0, instance_bytes);
        }
        self.queue.write_buffer(&self.buffers.clips, 0, clip_bytes);
        let frame = [size.0 as f32, size.1 as f32, 1.0f32, if self.dual { 1.0f32 } else { 0.0f32 }];
        self.queue.write_buffer(&self.uniforms, 0, bytemuck::cast_slice(&frame));
        for b in batches {
            self.pipeline(format, b.blend);
        }
        let mut pass = encoder.begin_render_pass(&wgpu::RenderPassDescriptor {
            label: Some("chat"),
            color_attachments: &[Some(wgpu::RenderPassColorAttachment {
                view,
                depth_slice: None,
                resolve_target: None,
                ops: wgpu::Operations {
                    load: wgpu::LoadOp::Clear(wgpu::Color {
                        r: clear[0] as f64,
                        g: clear[1] as f64,
                        b: clear[2] as f64,
                        a: clear[3] as f64,
                    }),
                    store: wgpu::StoreOp::Store,
                },
            })],
            ..Default::default()
        });
        pass.set_bind_group(0, self.bind_group.as_ref().unwrap(), &[]);
        pass.set_vertex_buffer(0, self.buffers.instances.slice(..));
        for b in batches {
            if b.count == 0 {
                continue;
            }
            let pipeline = self
                .pipelines
                .iter()
                .find(|(f, bl, _)| *f == format && *bl == b.blend)
                .map(|p| &p.2)
                .unwrap();
            pass.set_pipeline(pipeline);
            pass.draw(0..4, b.first..b.first + b.count);
        }
    }
}

fn with_gpu<R>(f: impl FnOnce(&mut Gpu) -> R) -> Option<R> {
    let mut guard = GPU.lock().ok()?;
    if guard.is_none() {
        if *FAILED.lock().unwrap() {
            return None;
        }
        match Gpu::create() {
            Some(g) => *guard = Some(g),
            None => {
                *FAILED.lock().unwrap() = true;
                return None;
            }
        }
    }
    let gpu = guard.as_mut()?;
    if gpu.failed || *FAILED.lock().unwrap() {
        gpu.failed = true;
        return None;
    }
    Some(f(gpu))
}

unsafe fn slice<'a, T>(ptr: *const T, len: u32) -> &'a [T] {
    if ptr.is_null() || len == 0 {
        &[]
    } else {
        std::slice::from_raw_parts(ptr, len as usize)
    }
}

/// Creates the shared device if needed; false when no usable adapter exists.
#[no_mangle]
pub extern "C" fn jr_available(info: *mut JrInfo) -> bool {
    with_gpu(|gpu| {
        if !info.is_null() {
            let a = gpu.adapter.get_info();
            let mut out = JrInfo {
                backend: match a.backend {
                    wgpu::Backend::Dx12 => 1,
                    wgpu::Backend::Vulkan => 2,
                    wgpu::Backend::Metal => 3,
                    _ => 0,
                },
                max_texture: gpu.device.limits().max_texture_dimension_2d,
                adapter_name: [0; 64],
            };
            let bytes = a.name.as_bytes();
            let n = bytes.len().min(63);
            out.adapter_name[..n].copy_from_slice(&bytes[..n]);
            unsafe { *info = out };
        }
    })
    .is_some()
}

/// # Safety
/// `window` (and `display` where needed) must stay valid until
/// jr_surface_destroy.
#[no_mangle]
pub unsafe extern "C" fn jr_surface_create(kind: u32, window: *mut c_void, display: *mut c_void, width: u32, height: u32) -> *mut JrSurface {
    use raw_window_handle as rwh;
    let handles = match kind {
        JR_WINDOW_WIN32 => NonZeroIsize::new(window as isize).map(|hwnd| {
            (
                rwh::RawDisplayHandle::Windows(rwh::WindowsDisplayHandle::new()),
                rwh::RawWindowHandle::Win32(rwh::Win32WindowHandle::new(hwnd)),
            )
        }),
        JR_WINDOW_APPKIT => NonNull::new(window).map(|view| {
            (
                rwh::RawDisplayHandle::AppKit(rwh::AppKitDisplayHandle::new()),
                rwh::RawWindowHandle::AppKit(rwh::AppKitWindowHandle::new(view)),
            )
        }),
        JR_WINDOW_XLIB => (!window.is_null()).then(|| {
            (
                rwh::RawDisplayHandle::Xlib(rwh::XlibDisplayHandle::new(NonNull::new(display), 0)),
                rwh::RawWindowHandle::Xlib(rwh::XlibWindowHandle::new(window as std::os::raw::c_ulong)),
            )
        }),
        JR_WINDOW_WAYLAND => match (NonNull::new(window), NonNull::new(display)) {
            (Some(surface), Some(display)) => Some((
                rwh::RawDisplayHandle::Wayland(rwh::WaylandDisplayHandle::new(display)),
                rwh::RawWindowHandle::Wayland(rwh::WaylandWindowHandle::new(surface)),
            )),
            _ => None,
        },
        _ => None,
    };
    let Some((display_handle, window_handle)) = handles else {
        return std::ptr::null_mut();
    };
    with_gpu(|gpu| {
        let surface = unsafe {
            gpu.instance.create_surface_unsafe(wgpu::SurfaceTargetUnsafe::RawHandle {
                raw_display_handle: Some(display_handle),
                raw_window_handle: window_handle,
            })
        }
        .ok()?;
        let caps = surface.get_capabilities(&gpu.adapter);
        // plain (non-srgb) targets: blending matches qt's raster math
        let format = [wgpu::TextureFormat::Bgra8Unorm, wgpu::TextureFormat::Rgba8Unorm]
            .into_iter()
            .find(|f| caps.formats.contains(f))?;
        let present_mode = if caps.present_modes.contains(&wgpu::PresentMode::Mailbox) {
            wgpu::PresentMode::Mailbox
        } else {
            wgpu::PresentMode::Fifo
        };
        let alpha_mode = if caps.alpha_modes.contains(&wgpu::CompositeAlphaMode::Opaque) {
            wgpu::CompositeAlphaMode::Opaque
        } else {
            caps.alpha_modes[0]
        };
        let config = wgpu::SurfaceConfiguration {
            usage: wgpu::TextureUsages::RENDER_ATTACHMENT,
            format,
            width: width.max(1),
            height: height.max(1),
            present_mode,
            desired_maximum_frame_latency: 2,
            alpha_mode,
            view_formats: vec![],
            color_space: wgpu::SurfaceColorSpace::Auto,
        };
        Some(Box::into_raw(Box::new(JrSurface { surface, config, configured: false })))
    })
    .flatten()
    .unwrap_or(std::ptr::null_mut())
}

/// # Safety
/// `surface` must come from jr_surface_create.
#[no_mangle]
pub unsafe extern "C" fn jr_surface_destroy(surface: *mut JrSurface) {
    if !surface.is_null() {
        let _guard = GPU.lock();
        drop(Box::from_raw(surface));
    }
}

/// # Safety
/// `surface` must come from jr_surface_create.
#[no_mangle]
pub unsafe extern "C" fn jr_surface_resize(surface: *mut JrSurface, width: u32, height: u32) {
    if let Some(s) = surface.as_mut() {
        if s.config.width != width.max(1) || s.config.height != height.max(1) {
            s.config.width = width.max(1);
            s.config.height = height.max(1);
            s.configured = false;
        }
    }
}

/// Copies pixels into one of the shared textures (JR_TEX_*). Glyphs are one
/// byte per pixel, images BGRA premultiplied, statics/luts RGBA premultiplied.
///
/// # Safety
/// `data` must hold `stride * height` bytes.
#[no_mangle]
pub unsafe extern "C" fn jr_upload(texture: u32, x: u32, y: u32, width: u32, height: u32, stride: u32, data: *const u8) -> bool {
    if data.is_null() || width == 0 || height == 0 || texture > JR_TEX_LUTS {
        return false;
    }
    let bytes = slice(data, stride * height);
    with_gpu(|gpu| {
        let t = &gpu.textures[texture as usize];
        if x + width > t.width() || y + height > t.height() {
            return false;
        }
        gpu.queue.write_texture(
            wgpu::TexelCopyTextureInfo {
                texture: t,
                mip_level: 0,
                origin: wgpu::Origin3d { x, y, z: 0 },
                aspect: wgpu::TextureAspect::All,
            },
            bytes,
            wgpu::TexelCopyBufferLayout { offset: 0, bytes_per_row: Some(stride), rows_per_image: None },
            wgpu::Extent3d { width, height, depth_or_array_layers: 1 },
        );
        true
    })
    .unwrap_or(false)
}

/// Resizes a shared texture. `keep`: copies the old contents (growth);
/// otherwise the contents are discarded (reset).
#[no_mangle]
pub extern "C" fn jr_texture_resize(texture: u32, width: u32, height: u32, keep: bool) -> bool {
    if texture > JR_TEX_LUTS || width == 0 || height == 0 {
        return false;
    }
    with_gpu(|gpu| {
        let old = &gpu.textures[texture as usize];
        if old.width() == width && old.height() == height {
            return true;
        }
        if width > gpu.device.limits().max_texture_dimension_2d || height > gpu.device.limits().max_texture_dimension_2d {
            return false;
        }
        let new = texture_like(&gpu.device, old, width, height);
        if keep {
            let mut encoder = gpu.device.create_command_encoder(&Default::default());
            encoder.copy_texture_to_texture(
                old.as_image_copy(),
                new.as_image_copy(),
                wgpu::Extent3d { width: old.width().min(width), height: old.height().min(height), depth_or_array_layers: 1 },
            );
            gpu.queue.submit([encoder.finish()]);
        }
        gpu.textures[texture as usize] = new;
        gpu.bind_group = None;
        true
    })
    .unwrap_or(false)
}

/// Current size of a shared texture.
///
/// # Safety
/// `width` and `height` must be valid pointers.
#[no_mangle]
pub unsafe extern "C" fn jr_texture_size(texture: u32, width: *mut u32, height: *mut u32) -> bool {
    if texture > JR_TEX_LUTS || width.is_null() || height.is_null() {
        return false;
    }
    with_gpu(|gpu| {
        let t = &gpu.textures[texture as usize];
        *width = t.width();
        *height = t.height();
    })
    .is_some()
}

/// Decoration parameters, PARAM_WIDTH vec4 per job.
///
/// # Safety
/// `data` must hold `floats` floats.
#[no_mangle]
pub unsafe extern "C" fn jr_decoration_params(data: *const f32, floats: u32) -> bool {
    let values = slice(data, floats);
    if values.is_empty() || values.len() as u64 > PARAM_WIDTH * 4 * MAX_JOBS {
        return values.is_empty();
    }
    with_gpu(|gpu| gpu.queue.write_buffer(&gpu.params, 0, bytemuck::cast_slice(values))).is_some()
}

/// Draws a frame and presents it. 0: presented, 1: skipped (occluded,
/// outdated, timeout), -1: failed (fall back to raster).
///
/// # Safety
/// Pointers must hold the given counts; clips are 4 floats each.
#[no_mangle]
pub unsafe extern "C" fn jr_surface_render(
    surface: *mut JrSurface,
    instances: *const JrInstance,
    instance_count: u32,
    batches: *const JrBatch,
    batch_count: u32,
    clips: *const f32,
    clip_count: u32,
    clear: *const f32,
) -> i32 {
    let Some(s) = surface.as_mut() else { return -1 };
    let instances = slice(instances, instance_count);
    let batches = slice(batches, batch_count);
    let clips: &[[f32; 4]] = bytemuck::cast_slice(slice(clips, clip_count * 4));
    let clear = slice(clear, 4);
    let clear = if clear.len() == 4 { [clear[0], clear[1], clear[2], clear[3]] } else { [0.0; 4] };
    with_gpu(|gpu| {
        if !s.configured {
            s.surface.configure(&gpu.device, &s.config);
            s.configured = true;
        }
        let texture = match s.surface.get_current_texture() {
            wgpu::CurrentSurfaceTexture::Success(t) | wgpu::CurrentSurfaceTexture::Suboptimal(t) => t,
            wgpu::CurrentSurfaceTexture::Outdated | wgpu::CurrentSurfaceTexture::Lost => {
                s.configured = false;
                return 1;
            }
            wgpu::CurrentSurfaceTexture::Timeout | wgpu::CurrentSurfaceTexture::Occluded => return 1,
            wgpu::CurrentSurfaceTexture::Validation => return -1,
        };
        let view = texture.texture.create_view(&Default::default());
        let mut encoder = gpu.device.create_command_encoder(&Default::default());
        gpu.encode(&view, s.config.format, (s.config.width, s.config.height), instances, batches, clips, clear, &mut encoder);
        gpu.queue.submit([encoder.finish()]);
        gpu.queue.present(texture);
        let _ = gpu.device.poll(wgpu::PollType::Poll);
        if gpu.failed || *FAILED.lock().unwrap() {
            -1
        } else {
            0
        }
    })
    .unwrap_or(-1)
}

/// Renders into an offscreen texture and reads it back (tests and
/// diagnostics). `out` receives width*height*4 bytes BGRA premultiplied.
///
/// # Safety
/// Pointers must hold the given counts; `out` width*height*4 bytes.
#[no_mangle]
pub unsafe extern "C" fn jr_render_offscreen(
    width: u32,
    height: u32,
    instances: *const JrInstance,
    instance_count: u32,
    batches: *const JrBatch,
    batch_count: u32,
    clips: *const f32,
    clip_count: u32,
    clear: *const f32,
    out: *mut u8,
) -> bool {
    if out.is_null() || width == 0 || height == 0 {
        return false;
    }
    let instances = slice(instances, instance_count);
    let batches = slice(batches, batch_count);
    let clips: &[[f32; 4]] = bytemuck::cast_slice(slice(clips, clip_count * 4));
    let clear = slice(clear, 4);
    let clear = if clear.len() == 4 { [clear[0], clear[1], clear[2], clear[3]] } else { [0.0; 4] };
    with_gpu(|gpu| {
        let format = wgpu::TextureFormat::Bgra8Unorm;
        let target = gpu.device.create_texture(&wgpu::TextureDescriptor {
            label: Some("offscreen"),
            size: wgpu::Extent3d { width, height, depth_or_array_layers: 1 },
            mip_level_count: 1,
            sample_count: 1,
            dimension: wgpu::TextureDimension::D2,
            format,
            usage: wgpu::TextureUsages::RENDER_ATTACHMENT | wgpu::TextureUsages::COPY_SRC,
            view_formats: &[],
            texture_binding_view_dimension: None,
        });
        let view = target.create_view(&Default::default());
        let padded = (width * 4).div_ceil(256) * 256;
        let readback = gpu.device.create_buffer(&wgpu::BufferDescriptor {
            label: Some("readback"),
            size: padded as u64 * height as u64,
            usage: wgpu::BufferUsages::MAP_READ | wgpu::BufferUsages::COPY_DST,
            mapped_at_creation: false,
        });
        let mut encoder = gpu.device.create_command_encoder(&Default::default());
        gpu.encode(&view, format, (width, height), instances, batches, clips, clear, &mut encoder);
        encoder.copy_texture_to_buffer(
            wgpu::TexelCopyTextureInfo { texture: &target, mip_level: 0, origin: wgpu::Origin3d::ZERO, aspect: wgpu::TextureAspect::All },
            wgpu::TexelCopyBufferInfo {
                buffer: &readback,
                layout: wgpu::TexelCopyBufferLayout { offset: 0, bytes_per_row: Some(padded), rows_per_image: None },
            },
            wgpu::Extent3d { width, height, depth_or_array_layers: 1 },
        );
        gpu.queue.submit([encoder.finish()]);
        let slice_ = readback.slice(..);
        slice_.map_async(wgpu::MapMode::Read, |_| {});
        if gpu.device.poll(wgpu::PollType::wait_indefinitely()).is_err() {
            return false;
        }
        let Ok(data) = slice_.get_mapped_range() else { return false };
        for row in 0..height as usize {
            let src = &data[row * padded as usize..row * padded as usize + width as usize * 4];
            std::ptr::copy_nonoverlapping(src.as_ptr(), out.add(row * width as usize * 4), src.len());
        }
        drop(data);
        readback.unmap();
        !gpu.failed && !*FAILED.lock().unwrap()
    })
    .unwrap_or(false)
}

/// Frees the shared device once no surface uses it (all chats hidden).
#[no_mangle]
pub extern "C" fn jr_release() {
    if let Ok(mut guard) = GPU.lock() {
        *guard = None;
    }
}

#[allow(dead_code)]
fn _assert_layout() {
    const _: () = assert!(std::mem::size_of::<JrInstance>() == 32);
    let _ = NonZeroU32::new(1);
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn shader_validates() {
        for dual in [false, true] {
            check_variant(&shader_source(dual));
        }
    }

    fn check_variant(source: &str) {
        let module = match wgpu::naga::front::wgsl::parse_str(source) {
            Ok(m) => m,
            Err(e) => panic!("{}", e.emit_to_string(source)),
        };
        let mut validator = wgpu::naga::valid::Validator::new(
            wgpu::naga::valid::ValidationFlags::all(),
            wgpu::naga::valid::Capabilities::all(),
        );
        if let Err(e) = validator.validate(&module) {
            panic!("{}", e.emit_to_string(source));
        }
    }

    #[test]
    fn instance_layout() {
        assert_eq!(std::mem::size_of::<JrInstance>(), 32);
        assert_eq!(std::mem::size_of::<JrBatch>(), 12);
    }
}

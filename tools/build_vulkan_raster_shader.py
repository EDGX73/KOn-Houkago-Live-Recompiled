from pathlib import Path
import argparse,subprocess,hashlib,json,struct
root=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser();p.add_argument('--output-dir',type=Path,required=True);args=p.parse_args();args.output_dir.mkdir(parents=True,exist_ok=True)
source=root/'src/shaders/native_raster.comp';compiler=root/'third_party/glslang/bin/glslang.exe';spv=args.output_dir/'native_gpu_raster.spv'
subprocess.run([str(compiler),'-V','--target-env','vulkan1.0','-Os','-o',str(spv),str(source)],check=True)
data=spv.read_bytes();words=struct.unpack('<'+'I'*(len(data)//4),data)
fast_source=root/'src/shaders/native_raster_fast.comp';fast_spv=args.output_dir/'native_gpu_raster_fast.spv'
subprocess.run([str(compiler),'-V','--target-env','vulkan1.0','-Os','-o',str(fast_spv),str(fast_source)],check=True)
fast_data=fast_spv.read_bytes();fast_words=struct.unpack('<'+'I'*(len(fast_data)//4),fast_data)
header=('#pragma once\n#include <cstdint>\nnamespace kon {\ninline constexpr std::uint32_t native_raster_shader[]={\n'
        +','.join(hex(w)+'u' for w in words)+'};\ninline constexpr std::uint32_t native_raster_fast_shader[]={\n'
        +','.join(hex(w)+'u' for w in fast_words)+'};\n}\n')
(args.output_dir/'native_gpu_raster_shader.hpp').write_text(header,encoding='utf-8')
graphics=root/'src/shaders/graphics'
def spirv(name,defines=()):
    out=args.output_dir/('graphics_'+name.replace('.','_')+''.join('_'+d.lower() for d in defines)+'.spv')
    subprocess.run([str(compiler),'-V','--target-env','vulkan1.0','-Os',*('-D'+d for d in defines),'-o',str(out),str(graphics/name)],check=True)
    raw=out.read_bytes();return struct.unpack('<'+'I'*(len(raw)//4),raw)
modules={'ge_vert':spirv('ge.vert'),'ge_flat':spirv('ge.frag'),'ge_texture':spirv('ge.frag',['TEX']),'ge_perspective':spirv('ge.frag',['TEX','PERSP']),
         'init_vert':spirv('init.vert'),'init_frag':spirv('init.frag'),'resolve':spirv('resolve.comp'),'scanout':spirv('scanout.comp'),'present_frag':spirv('present.frag'),'present565_frag':spirv('present565.frag'),'present565_win_frag':spirv('present565_win.frag')}
(args.output_dir/'native_gpu_graphics_shader.hpp').write_text('#pragma once\n#include <cstdint>\nnamespace kon {\n'
    +''.join('inline constexpr std::uint32_t graphics_'+name+'[]={'+','.join(hex(w)+'u' for w in code)+'};\n' for name,code in modules.items())+'}\n',encoding='utf-8')
sha=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
(args.output_dir/'native_gpu_raster_manifest.json').write_text(json.dumps({'source_sha256':sha(source),'fast_source_sha256':sha(fast_source),'edges_sha256':sha(source.with_name('present_edges.glsl')),'graphics_sources_sha256':{p.name:sha(p) for p in sorted(graphics.iterdir())},'compiler_sha256':sha(compiler),'shader_sha256':sha(spv),'fast_shader_sha256':sha(fast_spv),'generator_sha256':sha(Path(__file__)),'shader_owned_by_project':True,'float64_required':False,'int64_required':False},indent=2)+'\n',encoding='utf-8')

#version 450
#extension GL_ARB_separate_shader_objects : enable

#ifdef TW_TEXTURED
layout(binding = 0) uniform sampler2D gTextureSampler;
#endif

layout(location = 0) noperspective in vec2 texCoord;
layout(location = 1) noperspective in vec4 vertColor;
layout(location = 2) flat in int reivEffect;

layout(location = 0) out vec4 FragClr;
#ifndef TW_TEXTURED
float hash(vec2 p){
  vec3 v=fract(vec3(p.xyx)*.1031);
  v+=dot(v,v.yzx+33.33);
  return fract((v.x+v.y)*v.z);
}
float weatherSegmentSquared(vec2 p, vec2 a, vec2 b) {
    vec2 ab = b - a;
    vec2 d = p - a - ab * clamp(dot(p - a, ab) / dot(ab, ab), 0.0, 1.0);
    return dot(d, d);
}
// The opposite arms and their side branches are mirror images. Folding
// both coordinates finds the closest of those segments with three tests.
float snowArmSquared(vec2 p) {
    vec2 q = abs(p);
    float d = weatherSegmentSquared(q, vec2(0.0), vec2(0.83, 0.0));
    d = min(d, weatherSegmentSquared(q, vec2(0.52, 0.0), vec2(0.70, 0.18)));
    return min(d, weatherSegmentSquared(q, vec2(0.28, 0.0), vec2(0.40, 0.12)));
}
// REIV / ASCENT. Screen-space, texture-free background.
const vec3 PURPLE = vec3(142.,109.,255.)/255.;
const vec3 BLUE = vec3(84.,157.,254.)/255.;
const vec3 TEAL = vec3(52.,225.,211.)/255.;
vec3 palette(float x) {
    x=clamp(x,0.,1.);
    return mix(mix(PURPLE,BLUE,smoothstep(0.,.55,x)),TEAL,smoothstep(.45,1.,x));
}
float roundBox(vec2 p, vec2 b, float r) {
    vec2 q=abs(p)-b+r;
    return length(max(q,0.))+min(max(q.x,q.y),0.)-r;
}
float softGlow(vec2 p, vec2 center, vec2 size) {
    vec2 q=(p-center)/size;
    return exp(-dot(q,q));
}
vec2 localPoint(vec2 p,vec2 center,float angle) {
    vec2 d=p-center; float c=cos(angle),s=sin(angle);
    return vec2(c*d.x+s*d.y,-s*d.x+c*d.y);
}
vec3 panel(vec3 col,vec2 p,vec2 center,vec2 size,float angle,float radius,float shade,float t,float offset,float pixel) {
    vec2 q=localPoint(p,center,angle);
    // The bend displaces y by at most .09. Beyond this bound the
    // maximum shadow contribution is below half an 8-bit color step.
    vec2 outside = abs(q) - size - vec2(0., .09);
    if(max(outside.x, outside.y) > .24)
        return col;
    // Slightly bent, broad glass-like surfaces.
    q.y+=.065*sin(q.x*2.5+offset)+.025*cos(q.x*4.1-t+offset);
    float d=roundBox(q,size,radius);
    float mask=1.-smoothstep(-pixel,pixel,d);
    float shadow=exp(-max(d,0.)*23.)*(1.-mask);
    col*=1.-shadow*.22;
    // Outside the silhouette, only the shadow contributes.
    if(d > pixel*2.1)
        return col;
    float k=clamp(.36+p.x*.37+p.y*.38,0.,1.);
    vec3 tint=palette(k);
    float along=clamp(q.x/(size.x*2.)+.5,0.,1.);
    float heightFraction=clamp(q.y/(size.y*2.)+.5,0.,1.);
    float wx=(q.x-.20-.15*sin(t+offset))/.93;
    float wash=exp(-wx*wx);
    float ry=(heightFraction-.77-.05*sin(q.x*2.4+t+offset))/.29;
    float reflection=exp(-ry*ry);
    vec3 face=vec3(.075,.087,.135)+tint*(.028+shade*(.19*wash+.105*reflection+.05*along));
    face*=.72+.28*smoothstep(0.,.6,heightFraction);
    float inner=exp(-max(-d,0.)*52.);
    // Bevel response: brighter upper edge, restrained lower edge.
    float upper=smoothstep(.12,.88,heightFraction);
    float bevel=inner*(.055+.20*upper)*(.35+.65*wash)*shade;
    face+=tint*bevel;
    float fine=(1.-smoothstep(pixel*.45,pixel*2.1,abs(d)))*(.035+.09*upper)*shade;
    return mix(col,face,mask*.92)+tint*fine;
}
vec4 ReivAscent(vec2 uv, float seconds, float camera){
    vec2 pixelUv = fwidth(uv);
    // x uses aspect-correct coordinates; artwork is anchored to the right.
    float ar=pixelUv.y/pixelUv.x;
    vec2 p=(uv-vec2(.5))*vec2(ar,1.)+vec2((camera-.5)*.65,(camera-.5)*.30);
    float t=mod(seconds,20.)*0.3141592654;
    float pixel=pixelUv.y;
    float right=ar*.5;
    vec3 col=vec3(.061,.069,.102);
    col+=PURPLE*.105*softGlow(p,vec2(-right*.75,-.32),vec2(.65,.52));
    col+=BLUE*.060*softGlow(p,vec2(right,.40),vec2(.80,.66));
    col+=TEAL*.065*softGlow(p,vec2(right*.94,.22),vec2(.55,.64));
    float drift=.052*sin(t), breathe=.035*cos(t);
    // Ascending overlapping broad slabs, cropped by the viewport.
    col=panel(col,p,vec2(right-.17,-.36+drift),vec2(1.02,.255),.73+breathe,.095,.76,t,1.6,pixel);
    col=panel(col,p,vec2(right-.01,.005+drift*.65),vec2(1.04,.254),.73+breathe,.115,1.00,t,.4,pixel);
    col=panel(col,p,vec2(right+.12,.34+drift*.4),vec2(1.00,.239),.73+breathe,.115,.82,t,-.8,pixel);
    // Left-bottom echo, very subdued and away from menu controls.
    col=panel(col,p,vec2(-right-.31,-.77-drift*.55),vec2(.91,.21),.73+breathe,.105,.42,t,2.4,pixel);
    float calm=1.-.20*softGlow(p,vec2(-right*.34,.12),vec2(.78,.72));
    col*=calm;
    col*=1.-.16*pow(abs(uv.y-.5)*2.,2.);
    // Screen-stable dither to reduce gradient banding.
    float noise=fract(52.9829189*fract(dot(uv / pixelUv,vec2(.06711056,.00583715))));
    col+= (noise-.5)/255.;

    return vec4(clamp(col,0.,1.),1.);
}
#endif

void main()
{
#ifdef TW_TEXTURED
	vec4 tex = texture(gTextureSampler, texCoord);
	FragClr = tex * vertColor;
#else
	// The menu submits a reserved UV range for its untextured Reiv Ascent quad.
	if(texCoord.x < -2.5 && texCoord.x > -4.5)
	{
		vec3 timeBytes = floor(vertColor.rgb * 255.0 + 0.5);
		float seconds = dot(timeBytes, vec3(1.0, 256.0, 0.0)) / 256.0;
		vec2 reivUv = vec2(texCoord.x + 4.0, 1.0 - texCoord.y);
		FragClr = ReivAscent(reivUv, seconds, 128.0 / 255.0);
		if(vertColor.b > 0.75)
		{
			float fade = 0.3744 * (1.0 - smoothstep(0.0, 0.43, reivUv.x));
			float dither = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5;
			FragClr.rgb = clamp(FragClr.rgb * (1.0 - fade) + dither / 255.0, 0.0, 1.0);
		}
	}
	else if(texCoord.x >= -8.001 && texCoord.x <= -6.999)
	{
		float u = clamp(texCoord.x + 8.0, 0.0, 1.0);
		float d = abs(texCoord.y * 2.0 - 1.0);
		float endFade = smoothstep(0.0, 0.065, u) * (1.0 - smoothstep(0.955, 1.0, u));
		float ripple = 0.87 + 0.13 * cos(u * 42.0);
		float halo = exp(-d * d * 6.5) * 0.35;
		float core = exp(-d * d * 29.0) * ripple;
		FragClr = vec4(mix(vertColor.rgb, vec3(1.0), core * 0.76),
			clamp((halo + core) * vertColor.a * endFade, 0.0, 1.0));
	}
	else if(texCoord.x >= -34.001 && texCoord.x <= -23.001)
	{
		float style = floor((-texCoord.x - 23.0) * .5);
		float u = fract(texCoord.x);
		float y = texCoord.y * 2.0 - 1.0;
		float wave = sin(u * (31.0 + style * 6.0));
		float spine = abs(y - wave * (.20 + .045 * style));
		float ink = exp(-spine * spine * (24.0 + style * 3.0));
		float stream = exp(-abs(y * .84 + cos(u * 33.0 + style) * .33) * 12.0);
		float beads = pow(.5 + .5 * cos(u * (45.0 + 11.0 * style)), 5.0);
		float power = (ink * (.62 + .24 * beads) + stream * .46) * (1.0 - smoothstep(.62, 1.0, abs(y)));
		FragClr = vec4(mix(vertColor.rgb, vec3(1.), ink * .65), vertColor.a * clamp(power, 0., 1.));
	}
	else if((texCoord.x >= -36.001 && texCoord.x <= -34.999) || (texCoord.x >= -38.001 && texCoord.x <= -36.999))
	{
		vec2 p = 2.0 * vec2(fract(texCoord.x) - .5, texCoord.y - .5);
		float r = length(p);
		float angle = atan(p.y, p.x + .0001);
		float spirals = pow(.5 + .5 * cos(angle * 3.0 + r * 16.0), 6.0);
		float ring = exp(-abs(r - .55) * 22.0) * (.52 + .48 * cos(angle * 5.0));
		float strength = texCoord.x < -37.0 ? ring : spirals * (.25 + .75 * r);
		float core = exp(-r * 6.0);
		FragClr = vec4(mix(vertColor.rgb, vec3(1.), core * .8), vertColor.a * clamp((strength + core) * (1.0 - smoothstep(.66, 1., r)), 0., 1.));
	}
	else if(texCoord.x >= -14.001 && texCoord.x <= -12.999)
	{
		vec2 p = 2.0 * vec2(texCoord.x + 13.5, texCoord.y - 0.5);
		float r = length(p);
		float age = vertColor.r;
		float style = floor(vertColor.g * 3.0 + 0.5);
		float phase = r * (18.0 + style * 6.0) - age * 17.0 + sin(p.y * 14.0) * style * .4;
		float wave = sin(phase) * .5 + .5;
		float ring = exp(-abs(r - age * .6 - .22) * (8.0 + style * 3.0));
		float alpha = (wave * .16 + ring * .55) * vertColor.a * (1.0 - age) * (1.0 - smoothstep(.45, 1.0, r));
		vec3 tint = mix(vec3(.66,.85,1.), vec3(1.,.73,.46), step(.5, style) * (1.0 - step(1.5, style)));
		FragClr = vec4(tint, alpha);
	}
	else if(reivEffect == 9)
	{
		vec2 p = (texCoord - vec2(-416.0, -50.0)) * 2.0;
		float r = length(p);
		if(r >= 0.95)
			discard;
		float energy = vertColor.a;
		float age = 1.0 - energy;
		float phase = (atan(p.y, p.x + 0.00001) + 3.14159265) * 1.59;
		float spoke = floor(phase);
		float noise = hash(vec2(spoke, 7.0));
		float ray = exp(-abs(fract(phase) - 0.5) * (12.0 + 12.0 * r));
		float reach = (0.24 + age * 0.64) * mix(0.62, 1.0, noise);
		float streak = ray * smoothstep(0.03, 0.18, r) * (1.0 - smoothstep(reach * 0.62, reach, r));
		float core = exp(-r * r * 22.0);
		float ring = exp(-abs(r - age * 0.62) * 36.0) * age * 0.30;
		float alpha = clamp((core + streak + ring) * energy * (1.0 - smoothstep(0.72, 0.94, r)), 0.0, 1.0);
		FragClr = vec4(mix(vertColor.rgb, vec3(1.0), clamp(core + streak * 0.65, 0.0, 1.0)), alpha);
	}
	else if(texCoord.x >= -6.001 && texCoord.x <= -4.999)
	{
		float fade = 1.0 - smoothstep(0.0, 1.0, texCoord.x + 6.0);
		float grain = (hash(gl_FragCoord.xy) - 0.5) * 1.8 / 255.0;
		FragClr = vec4(vertColor.rgb, clamp(fade * (vertColor.a + grain), 0.0, 1.0));
	}
	else if(reivEffect == 12)
	{
		vec2 uv = (texCoord - vec2(-309.99, 96.01)) / 0.98;
		float aspect = dot(round(vertColor.rg * 255.0), vec2(256.0, 1.0)) * (240.0 / 65535.0);
		float seed = round(vertColor.b * 255.0);
		float center = 0.36 + 0.16 * 4.0 * uv.x * (1.0 - uv.x);
		vec2 p = vec2(uv.x * aspect * 7.5, uv.y - center);
		float coverage = 0.0;
		vec3 color = vec3(0.025, 0.085, 0.063);
		for(int k = -2; k <= 2; ++k)
		{
			float cell = floor(p.x) + float(k);
			for(int j = 0; j < 4; ++j)
			{
				float layer = float(j);
				float r = hash(vec2(cell + seed * 31.0, layer + 5.7));
				float q = hash(vec2(cell * 0.71, layer * 11.0 + seed));
				float side = j % 2 == 0 ? -1.0 : 1.0;
				vec2 a = vec2(cell + r, (q - 0.5) * 0.16);
				vec2 tip = a + vec2((q - 0.39) * 2.7, side * (0.17 + 0.25 * r));
				vec2 ray = tip - a;
				float along = clamp(dot(p - a, ray) / dot(ray, ray), 0.0, 1.0);
				float d = length((p - a - ray * along) * vec2(0.18, 1.0));
				float needle = 1.0 - smoothstep(0.010, 0.026, d);
				vec3 green = mix(vec3(0.012, 0.082, 0.055), vec3(0.16, 0.36, 0.25), q);
				float frost = smoothstep(0.73, 0.98, along) * smoothstep(0.28, 0.74, r);
				green = mix(green, vec3(0.92, 0.97, 0.94), frost);
				color = mix(color, green, needle * 0.94);
				coverage = max(coverage, needle);
			}
		}
		float core = 1.0 - smoothstep(0.06, 0.17, abs(p.y));
		float ends = smoothstep(0.0, 0.65, min(uv.x, 1.0 - uv.x) * aspect);
		FragClr = vec4(color, max(coverage, core * 0.94) * ends * vertColor.a);
	}
	else if(reivEffect == 13)
	{
		vec2 p = ((texCoord - vec2(-308.99, 96.01)) / 0.98 - 0.5) * 2.0;
		float r = length(p);
		float glass = 1.0 - smoothstep(0.15, 0.25, r);
		float glow = exp(-r * r * 7.2) * (1.0 - smoothstep(0.60, 1.0, r));
		vec3 warm = mix(vertColor.rgb, vec3(1.0, 0.98, 0.88), glass);
		FragClr = vec4(warm, clamp(glass + glow * 0.49, 0.0, 1.0) * vertColor.a);
	}
	else if(reivEffect == 11)
	{
		vec2 uv = clamp((texCoord - vec2(-310.99, 96.01)) / 0.98, vec2(0.0), vec2(1.0));
		float aspect = dot(round(vertColor.rg * 255.0), vec2(256.0, 1.0)) * (520.0 / 65535.0);
		float x = uv.x * aspect;
		float ends = smoothstep(0.0, 0.56, min(x, aspect - x));
		float wave = 0.079 * sin(x * 2.18 + 0.8) + 0.045 * sin(x * 0.83) + 0.021 * sin(x * 5.31);
		float top = mix(0.49, 0.165 + wave, ends);
		float bottom = mix(0.49, 0.88 + 0.055 * sin(x * 1.93) + 0.025 * sin(x * 3.66 + 1.0), ends);
		float edge = smoothstep(top - 0.025, top + 0.045, uv.y);
		float underside = 1.0 - smoothstep(bottom - 0.18, bottom, uv.y);
		float shade = smoothstep(top, max(top + 0.01, bottom - 0.06), uv.y);
		vec3 ice = mix(vec3(0.98, 0.99, 1.0), vec3(0.59, 0.70, 0.82), shade);
		FragClr = vec4(ice - hash(gl_FragCoord.xy) * 0.027, edge * underside * ends * vertColor.a);
	}
	else if((reivEffect >= 1 && reivEffect <= 8) || reivEffect == 10)
	{
		float wStyle = reivEffect == 10 ? 8.0 : float(reivEffect - 1);
		vec2 center = reivEffect == 10 ? vec2(-311.5, 96.5) : vec2(-480.0 + wStyle * 8.0, -50.0);
		vec2 localUv = texCoord - center + 0.5;
		vec2 p = (localUv - 0.5) * 2.0;
		float uvEdge = min(min(localUv.x, 1.0 - localUv.x), min(localUv.y, 1.0 - localUv.y));
		if(uvEdge <= 0.025)
			discard;
		float edgeFade = smoothstep(0.025, 0.10, uvEdge);
		float r = length(p);
		float mask = 0.0;
		vec3 tint = vertColor.rgb;
		if(wStyle < 0.5 || (wStyle > 4.5 && wStyle < 5.5))
		{
			float taper = mix(0.14, 0.04, clamp((-p.y + 1.0) * 0.5, 0.0, 1.0));
			float tip = p.x / taper;
			float core = exp(-tip * tip * 2.2) * (1.0 - smoothstep(0.25, 1.0, abs(p.y)));
			float halo = exp(-tip * tip * 0.28) * (1.0 - smoothstep(0.0, 1.0, abs(p.y))) * 0.35;
			mask = clamp(core + halo, 0.0, 1.0);
			tint = mix(tint, vec3(1.0), core * 0.45);
		}
		else if(wStyle < 1.5)
		{
			// Three axes cover all six arms. Keep distances squared until
			// the final smoothstep to avoid a square root for every segment.
			const float Sin60 = 0.8660254;
			float crystal = snowArmSquared(p);
			crystal = min(crystal, snowArmSquared(vec2(0.5 * p.x + Sin60 * p.y, -Sin60 * p.x + 0.5 * p.y)));
			crystal = min(crystal, snowArmSquared(vec2(-0.5 * p.x + Sin60 * p.y, -Sin60 * p.x - 0.5 * p.y)));
			mask = 1.0 - smoothstep(0.018, 0.055, sqrt(crystal));
			tint = mix(tint, vec3(1.0), 0.5);
		}
		else if(wStyle < 3.5)
		{
			float curve = p.y - 0.14 * sin(p.x * 3.2);
			float wisp = exp(-curve * curve * 18.0) * (1.0 - smoothstep(0.15, 1.0, abs(p.x)));
			mask = clamp(wisp, 0.0, 1.0);
		}
		else if(wStyle < 4.5)
		{
			float lx = p.x;
			float center = 0.06 * sin(lx * 3.0);
			float halfW = 0.48 * pow(max(0.0, 1.0 - lx * lx), 0.8);
			float body = (1.0 - smoothstep(-0.025, 0.035, abs(p.y - center) - halfW)) * (1.0 - smoothstep(0.92, 1.0, abs(lx)));
			float vein = 0.0;
			// Outside the leaf silhouette the veins cannot affect the color.
			if(body > 0.0)
			{
				float veins = weatherSegmentSquared(p, vec2(-0.88, -0.03), vec2(0.9, 0.03));
				for(int i = 0; i < 5; ++i)
				{
					float x = -0.65 + float(i) * 0.29;
					float width = 0.43 * pow(max(0.0, 1.0 - (x + 0.22) * (x + 0.22)), 0.8);
					veins = min(veins, weatherSegmentSquared(p, vec2(x, 0.06 * sin(x * 3.0)), vec2(x + 0.22, width * 0.82)));
					veins = min(veins, weatherSegmentSquared(p, vec2(x, 0.06 * sin(x * 3.0)), vec2(x + 0.22, -width * 0.82)));
				}
				vein = (1.0 - smoothstep(0.008, 0.027, sqrt(veins))) * body;
			}
			mask = body;
			tint *= mix(0.82, 1.12, clamp((p.y + 0.6) / 1.2, 0.0, 1.0));
			tint = mix(tint, tint * 0.65 + vec3(0.16, 0.12, 0.06), vein * 0.55);
		}
		else if(wStyle < 6.5)
		{
			float grain = exp(-r * r * 5.2) * (1.0 - smoothstep(0.55, 1.0, r));
			mask = clamp(grain, 0.0, 1.0);
		}
		else if(wStyle < 7.5)
		{
			vec2 mp = vec2(p.x, p.y - 0.42);
			float head = exp(-dot(mp, mp) * 18.0);
			float streak = p.x / mix(0.24, 0.04, clamp((0.42 - p.y) / 1.42, 0.0, 1.0));
			float tail = exp(-streak * streak * 2.5)
				* smoothstep(-1.0, 0.35, p.y) * (1.0 - smoothstep(0.35, 0.85, p.y));
			mask = clamp(head + tail * 0.78, 0.0, 1.0);
			tint = mix(tint, vec3(1.0), clamp(head * 0.85 + tail * 0.25, 0.0, 1.0));
		}
		else
		{
			vec2 q = abs(p);
			float star = min(q.x + 0.24 * q.y, q.y + 0.24 * q.x);
			float rays = (1.0 - smoothstep(0.11, 0.24, star)) * (1.0 - smoothstep(0.47, 0.93, r));
			float bloom = exp(-dot(p, p) * 4.7) * 0.35;
			mask = clamp(rays + bloom, 0.0, 1.0);
			tint = mix(tint, vec3(1.0), exp(-dot(p, p) * 14.0) * 0.78);
		}
		FragClr = vec4(tint, clamp(mask * vertColor.a * edgeFade, 0.0, 1.0));
	}
	else if(reivEffect == 13)
	{
		vec2 p = (texCoord - vec2(-308.5, 96.5)) * 2.0;
		float r = length(p);
		if(r >= 0.98)
			discard;
		float edge = 1.0 - smoothstep(0.68, 0.97, r);
		vec2 cloud = p + 0.13 * vec2(sin(p.y * 4.4 + p.x * 2.3), cos(p.x * 4.0 - p.y * 2.1));
		float layers = exp(-dot(cloud, cloud) * 4.0) * 0.55;
		for(int i = 0; i < 4; ++i)
		{
			float a = float(i) * 2.399963;
			vec2 q = cloud - vec2(cos(a), sin(a)) * (0.24 + 0.05 * float(i));
			layers += exp(-dot(q, q) * (11.0 + 1.3 * float(i))) * 0.18;
		}
		float wisps = 0.79 + 0.14 * sin(cloud.x * 13.0 + sin(cloud.y * 12.0)) + 0.07 * cos(cloud.y * 18.0 - p.x * 7.0);
		FragClr = vec4(vertColor.rgb * (0.75 + layers * 0.25), vertColor.a * edge * layers * wisps);
	}
	else
		FragClr = vertColor;
#endif
}

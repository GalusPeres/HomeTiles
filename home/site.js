// The displays of the docs (devices.js, made by make-devices.mjs): name, inch, width, height, status.
const DEVS=DEVICES.map(d=>[d.name,String(d.inch),d.w,d.h,d.status]);
// Schematic device, drawn to scale: `ppi` CSS pixels per inch of glass.
function sch(inch,w,h,ppi,accent){
  const d=Math.hypot(w,h),W=inch*w/d*ppi,H=inch*h/d*ppi;
  const cols=w>h?(inch>=7?5:4):(w==h?3:2),rows=w>h?(inch>=7?3:2):(w==h?3:4);
  let cells='';for(let i=0;i<cols*rows;i++)cells+='<i'+(accent&&i==1?' class="a"':'')+'></i>';
  return '<span class="sch" style="width:'+W.toFixed(0)+'px;height:'+H.toFixed(0)+'px;grid-template-columns:repeat('+cols+',1fr);grid-template-rows:repeat('+rows+',1fr);border-radius:'+Math.max(5,W*.05).toFixed(0)+'px">'+cells+'</span>';
}
const GH='<svg viewBox="0 0 16 16"><path d="M8 0C3.58 0 0 3.58 0 8c0 3.54 2.29 6.53 5.47 7.59.4.07.55-.17.55-.38 0-.19-.01-.82-.01-1.49-2.01.37-2.53-.49-2.69-.94-.09-.23-.48-.94-.82-1.13-.28-.15-.68-.52-.01-.53.63-.01 1.08.58 1.23.82.72 1.21 1.87.87 2.33.66.07-.52.28-.87.51-1.07-1.78-.2-3.64-.89-3.64-3.95 0-.87.31-1.59.82-2.15-.08-.2-.36-1.02.08-2.12 0 0 .67-.21 2.2.82.64-.18 1.32-.27 2-.27s1.36.09 2 .27c1.53-1.04 2.2-.82 2.2-.82.44 1.1.16 1.92.08 2.12.51.56.82 1.27.82 2.15 0 3.07-1.87 3.75-3.65 3.95.29.25.54.73.54 1.48 0 1.07-.01 1.93-.01 2.2 0 .21.15.46.55.38A8.01 8.01 0 0016 8c0-4.42-3.58-8-8-8z"/></svg>';
function topbar(on){
  document.write('<div class="top"><div class="wrap"><a class="brand" href="index.html"><img src="img/logo.svg" alt="">HomeTiles</a><nav>'+
  [['Panels','index.html#yours'],['Tiles','tiles.html'],['Docs','install.html']].map(l=>'<a href="'+l[1]+'"'+(l[0]==on?' class="on"':'')+'>'+l[0]+'</a>').join('')+
  '</nav><a class="gh" href="https://github.com/GalusPeres/HomeTiles" target="_blank" rel="noopener">'+GH+'342</a><a class="btn pri sm" href="index.html">Get started</a></div></div>');
}
function footer(){
  document.write('<footer><div class="wrap"><a class="brand" href="index.html" style="font-size:16px"><img src="img/logo.svg" style="width:22px;height:22px" alt="">HomeTiles</a><span>Free and open source, MIT.</span><nav><a href="install.html">Docs</a><a href="https://github.com/GalusPeres/HomeTiles/releases" target="_blank" rel="noopener">Releases</a><a href="https://github.com/GalusPeres/HomeTiles" target="_blank" rel="noopener">GitHub</a><a href="https://github.com/GalusPeres/HomeTiles/discussions" target="_blank" rel="noopener">Discussions</a><a href="https://buymeacoffee.com/galusperes" target="_blank" rel="noopener">Buy me a coffee</a></nav></div></footer>');
}

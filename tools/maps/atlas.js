// Draw the terrain once at a fixed resolution. The interactive viewport only scales the cached map.
const $ = query => document.querySelector(query);
const canvas = $("canvas"), paper = document.createElement("canvas");
const ctx = canvas.getContext("2d"), g = paper.getContext("2d");
const colors = {
  Soil:"#8f9e64", SoilRich:"#6c733d", GrasslandSoil:"#bac16d", MossyTerrain:"#627f46", Gravel:"#9c9281",
  Riverbank:"#ccb77b", MarshyTerrain:"#537766", Mud:"#796242", Ice:"#aedcde", VolcanicRock:"#534957",
  VolcanicRock_Smooth:"#908494", LavaDeep:"#f64a22", DryLakeBed:"#d7a86b", PackedDirt:"#cbab79",
  Sand:"#e9bf77", SoftSand:"#c88c54", WaterShallow:"#38a6ac", WaterDeep:"#17527a", Space:"#0b1425",
  Bridge:"#cf9058", WoodPlankFloor:"#ad7446", SterileTile:"#d3ece4", Concrete:"#858e91", MetalTile:"#637e92",
  PavedTile:"#b7ad96", TileSlate:"#607080", TileGranite:"#a19c9e", TileSandstone:"#e2ae6b",
  FlagstoneSlate:"#778088", FlagstoneLimestone:"#dfd2b4", FlagstoneGranite:"#ada695", FlagstoneSandstone:"#d3a16a",
  FineTileSlate:"#2f425f", FineTileMarble:"#f0e2d4", GoldTile:"#f7c548", SilverTile:"#afbfd0"
};
const woods = {Maple:"#d96930", Pine:"#275843", GrayPine:"#4a6966", Oak:"#52772e", Poplar:"#86a637",
  Cypress:"#346948", Willow:"#51875a", Birch:"#a5ac36", Bamboo:"#57952f", Palm:"#357e43", Drago:"#a67233"};
const stone = {BlocksLimestone:"#f4e1b3", BlocksSlate:"#798497", BlocksGranite:"#b4ad9f", BlocksSandstone:"#e5ad74",
  Steel:"#9bb3b9", WoodLog:"#b17a45", Plasteel:"#94d9e7"};
const collections = {ground:"Ground", orbital:"Orbital", large:"Fortresses", gear:"Armories"};
const keys = {
  zones:{"Arrival edge":"#ff7752","Defender post":"#71ffed","Center":"#ffce75"},
  power:{"Conduit":"#60fff2","Hidden":"#978cfe","Generator or battery":"#ffce75"},
  roof:{"Roof":"#dde5fd"}
};
const title = m => m.name.split("_").map(w => w === "ce" ? "CE" : w[0].toUpperCase()+w.slice(1)).join(" ");
const split = m => m.folder.endsWith("train") ? "Train" : "Eval";
const group = m => collections[m.folder.includes("/") ? m.folder.split("/")[0] : "ground"];
const enabled = key => $("#"+key).getAttribute("aria-pressed") === "true";
const hash = n => Math.imul(0x45d9f3b, n ^ (n >>> 16)) >>> 0;
const noise = n => hash(hash(n+3518)) / 4294967296;
const point = i => [i%map.w, Math.floor(i/map.w)];
let map, tiles, labels, shown, active="All", zoom=1, offsetX=0, offsetY=0, scale, dx, dy, drag;
const tile = 12;

function rect(x,y,w,h,c) {
  g.fillStyle=c;
  g.fillRect(x,y,w,h);
}
function shaded(x,y,w,h,c) {
  rect(x+1,y+2,w,h,"#141a21a0");
  rect(x,y,w,h,"#222b31");
  rect(x+1,y+1,w-2,h-3,c);
  rect(x+1,y+1,w-2,1,"#fff7db66");
}
function terrain(i, name) {
  const [u,v] = point(i), x=u*tile, y=v*tile;
  const tint=noise(i);
  rect(x,y,tile,tile,colors[name] || "#a48b72");
  if (name === "Space") {
    if (tint > .94) rect(x+4,y+4,tint>.995?3:1,1,"#d5f2ff96");
    return;
  }
  if (name.startsWith("Water") || name === "LavaDeep") {
    if (tint>.64) rect(x+Math.floor(noise(i+4)*6),y+4,5,1,"#c9ffff58");
    for (const [ax,ay] of [[0,1],[0,-1],[1,0],[-1,0]]) {
      if (u+ax<0 || u+ax>=map.w || v+ay<0 || v+ay>=map.h) continue;
      const other=tiles[i+ax+ay*map.w];
      if (!other.startsWith("Water") && other!==name && other!=="Bridge") {
        rect(x+(ax>0?10:0), y+(ay>0?10:0), ax?2:12, ay?2:12, name==="LavaDeep"?"#ffcc48":"#aee9cc99");
      }
    }
  } else if (name==="Bridge" || name==="WoodPlankFloor") {
    for (let j=0;j<12;j+=4) rect(x,y+j,12,1,"#54321b8c");
    if (name==="Bridge") rect(x+1,y+1,2,2,"#554937");
  } else if (/Tile|Concrete|Flagstone/.test(name)) {
    rect(x,y,12,1,"#132a3933");
    rect(x,y,1,12,"#132a3933");
    if (name==="MetalTile") rect(x+1,y+1,2,1,"#a5c8da");
  } else {
    const tufts=noise(Math.floor(u/5)+Math.floor(v/5)*791);
    if (tufts > .5) rect(x,y,12,12,"#f6eaba0c");
    if (tint > .44) rect(x+3,y+4,3,2,"#24392725");
    if (tint < .32) rect(x+5,y+7,2,2,"#fff5ba36");
  }
  rect(x,y,12,12,tint>.6?"#fff4ce0b":"#1522340b");
}
function structure(key, [i,w,h]) {
  const [name, material]=key.split("/");
  const [u,v]=point(i), x=u*tile, y=v*tile, a=w*tile, b=h*tile;
  for (let k=0;k<w;k++) for (let j=0;j<h;j++) labels[i+k+j*map.w].push(key.replace("/", " · "));
  if (name.startsWith("Plant_Tree")) {
    const color=woods[name.slice(10)] || "#517432";
    rect(x-1,y+3,15,11,"#132b2da1");
    rect(x,y-3,10,14,color);
    rect(x-3,y,16,8,color);
    rect(x+1,y-3,7,3,"#ffef8377");
    rect(x-2,y,6,4,"#f6ff9f45");
    rect(x+6,y+5,6,5,"#19372d66");
  } else if (name.startsWith("Plant_")) {
    rect(x+1,y+1,9,9,"#4d5925");
    rect(x+2,y+2,7,3,name==="Plant_Corn"?"#f5c24d":name==="Plant_Cotton"?"#fff3df":"#b9cc5a");
    rect(x+4,y+5,4,4,"#82aa42");
  } else if (name==="Granite" || name==="Slate") {
    rect(x,y,12,12,name==="Granite"?"#685e56":"#424558");
    rect(x,y,11,10,noise(i)>.5?"#857e744d":"#030b221f");
    rect(x+1,y+1,7,2,"#ddd7c52c");
  } else if (name==="Wall" || name==="GravshipHull") {
    shaded(x,y,a,b,stone[material] || "#bacacc");
    if (name==="GravshipHull") rect(x+2,y+3,a-4,3,"#c0edf1");
  } else if (/Door|Autodoor|VacBarrier/.test(name)) {
    shaded(x,y,a,b,name==="VacBarrier"?"#55ebf8":"#f29734");
    rect(x+5,y+2,2,8,"#674727");
  } else if (name==="StandingLamp") {
    rect(x+2,y+2,8,8,"#aa7124");
    rect(x+3,y+3,6,6,"#fff3ac");
  } else if (name.startsWith("Turret_")) {
    shaded(x+1,y+1,a-2,b-2,"#ed6449");
    rect(x+a/2-2,y-2,4,b/2+4,"#343946");
  } else if (/Generator|Battery|OxygenPump|GravEngine/.test(name)) {
    shaded(x,y,a,b,"#377d83");
    for (let k=3;k<a-2;k+=5) rect(x+k,y+3,2,b-7,"#6cded1");
  } else if (/^Chunk|Sandbags|Barricade/.test(name)) {
    shaded(x+1,y+2,10,9,name.startsWith("Chunk")?"#a39f91":"#c89761");
  } else if (/Bed|Shelf|Table|Bench|Chair/.test(name)) {
    shaded(x+1,y+1,a-2,b-2,name.includes("Bed")?"#8fc1d0":"#a7815b");
    if (name.includes("Bed")) rect(x+2,y+2,a-4,4,"#e7f3df");
  } else if (name==="Building_OutfitStand") {
    shaded(x,y,a,b,"#edbfff");
  } else {
    const item=/^Gun_|^Apparel_|^Weapon_|^MeleeWeapon_|^Medicine/.test(name);
    shaded(x+2,y+2,a-4,b-4,item?"#f5cc74":"#9b9a8d");
  }
}

function render() {
  const legend=$("#legend");
  legend.replaceChildren();
  for (const [layer,entries] of Object.entries(keys)) if (enabled(layer)) {
    for (const [name,color] of Object.entries(entries)) {
      const label=document.createElement("span");
      label.textContent=name;
      label.style.setProperty("--mark",color);
      legend.append(label);
    }
  }
  paper.width=map.w*tile;
  paper.height=map.h*tile;
  tiles=Array(map.w*map.h).fill(map.ground);
  for (const [type,cells] of Object.entries(map.terrain)) for (const i of cells) tiles[i]=type;
  labels=tiles.map(t=>[t]);
  for (const layer of [map.foundations,map.wires,map.roofs]) {
    for (const [type,cells] of Object.entries(layer)) for (const i of cells) labels[i].push(type);
  }
  for (const i of map.posts) labels[i].push("Defender post");
  labels[map.center].push("Colony center");
  for (const i of map.foundations.Bridge || []) tiles[i]="Bridge";
  tiles.forEach((t,i)=>terrain(i,t));
  for (const [name,items] of Object.entries(map.things)) {
    for (const item of items) structure(name,item);
  }
  for (const [i] of map.things.StandingLamp || []) {
    const [u,v]=point(i), x=u*tile+6, y=v*tile+6;
    const glow=g.createRadialGradient(x,y,0,x,y,34);
    glow.addColorStop(0,"#ffce6599");
    glow.addColorStop(1,"#ffbb4400");
    rect(x-34,y-34,68,68,glow);
  }
  if (enabled("roof")) {
    for (const cells of Object.values(map.roofs)) for (const i of cells) {
      const [x,y]=point(i);
      rect(x*tile,y*tile,tile,tile,"#dde5fd9c");
    }
  }
  if (enabled("power")) {
    rect(0,0,paper.width,paper.height,"#09151cb3");
    for (const [name,cells] of Object.entries(map.wires)) for (const i of cells) {
      const [x,y]=point(i);
      rect(x*tile,y*tile,12,12,name==="HiddenConduit"?keys.power.Hidden:keys.power.Conduit);
    }
    for (const [key,items] of Object.entries(map.things)) if (/Generator|Battery/.test(key)) {
      for (const [i,w,h] of items) {
        const [x,y]=point(i);
        rect(x*tile,y*tile,w*tile,h*tile,keys.power["Generator or battery"]);
      }
    }
  }
  draw();
}

function draw() {
  const ratio=window.devicePixelRatio || 1;
  const w=canvas.clientWidth, h=canvas.clientHeight;
  canvas.width=w*ratio;
  canvas.height=h*ratio;
  ctx.scale(ratio,ratio);
  scale=Math.max(.01,Math.min((w-24)/map.w,(h-24)/map.h))*zoom;
  // Keep the map in view when panning, especially after zooming to a corner fort.
  const bound=(offset,limit)=>Math.min(limit, Math.max(-limit,offset));
  offsetX=bound(offsetX,Math.max(0,(map.w*scale-w)/2+12));
  offsetY=bound(offsetY,Math.max(0,(map.h*scale-h)/2+12));
  dx=(w-map.w*scale)/2+offsetX;
  dy=(h-map.h*scale)/2+offsetY;
  ctx.imageSmoothingEnabled=scale<tile;
  ctx.imageSmoothingQuality="high";
  ctx.drawImage(paper,dx,dy,map.w*scale,map.h*scale);
  if (!enabled("zones")) return;
  ctx.fillStyle=keys.zones["Arrival edge"];
  for (const side of map.edges) {
    const vertical=side==="west"||side==="east";
    ctx.fillRect(dx+(side==="east"?map.w*scale:side==="west"?-4:0),
                 dy+(side==="south"?map.h*scale:side==="north"?-4:0),
                 vertical?4:map.w*scale, vertical?map.h*scale:4);
  }
  ctx.lineWidth=1.5;
  ctx.strokeStyle="#0d2329";
  for (const i of [...map.posts,map.center]) {
    const [x,y]=point(i);
    ctx.beginPath();
    ctx.arc(dx+(x+.5)*scale,dy+(y+.5)*scale,Math.max(3,Math.min(9,.52*scale)),0,2*Math.PI);
    ctx.fillStyle=i===map.center?keys.zones.Center:keys.zones["Defender post"];
    ctx.fill();
    ctx.stroke();
  }
}

function fit() {
  offsetX=offsetY=0;
  zoom=1;
  draw();
}
function magnify(factor, x=canvas.clientWidth/2, y=canvas.clientHeight/2) {
  const next=Math.min(12,Math.max(1,zoom*factor));
  if (next===1) return fit();
  const k=next/zoom;
  offsetX=offsetX*k+(x-canvas.clientWidth/2)*(1-k);
  offsetY=offsetY*k+(y-canvas.clientHeight/2)*(1-k);
  zoom=next;
  draw();
}
function choose(m) {
  map=m;
  active=active==="All"?active:split(map);
  shown=layouts.filter(item => active==="All" || split(item)===active);
  $("h1").textContent=title(m);
  $("#meta").textContent=[split(m),group(m),m.w+" × "+m.h,m.posts.length+" posts"].join("  /  ");
  $("code").textContent="maps/"+m.folder+"/"+m.name+".json";
  $("output").textContent="";
  $("#picker").value=m.name;
  history.replaceState(null,"","#"+m.name);
  for (const button of document.querySelectorAll("nav button")) {
    button.setAttribute("aria-pressed",button.textContent===active);
  }
  const list=$("#list");
  list.replaceChildren();
  for (const label of Object.values(collections)) {
    const heading=document.createElement("small");
    heading.textContent=label;
    list.append(heading);
    for (const item of shown.filter(item=>group(item)===label)) {
      const button=document.createElement("button");
      button.setAttribute("aria-current",item===map);
      button.title=split(item);
      button.textContent=title(item);
      const mark=document.createElement("i");
      mark.className=split(item).toLowerCase();
      button.append(mark);
      button.onclick=()=>choose(item);
      list.append(button);
    }
  }
  list.querySelector('[aria-current="true"]').scrollIntoView({block:"nearest"});
  zoom=1;
  offsetX=offsetY=0;
  render();
}
for (const item of layouts) $("#picker").add(new Option(split(item)+" / "+title(item),item.name));
$("#picker").onchange=e=>choose(layouts.find(m=>m.name===e.target.value));
for (const button of document.querySelectorAll("nav button")) {
  button.onclick=()=>{
    active=button.textContent;
    choose(active==="All" || split(map)===active ? map : layouts.find(m=>split(m)===active));
  };
}
for (const button of document.querySelectorAll("section button")) button.onclick=()=>{
  button.setAttribute("aria-pressed",!enabled(button.id));
  render();
};
function step(n) {
  choose(shown[(shown.indexOf(map)+n+shown.length)%shown.length]);
}
$("#prev").onclick=()=>step(-1);
$("#next").onclick=()=>step(1);
$("#fit").onclick=fit;
$("#base").onclick=()=>{
  const [x,y]=point(map.center);
  const span=Math.min(canvas.clientWidth,canvas.clientHeight)-24;
  const unit=scale/zoom;
  zoom=Math.max(1,Math.min(12,span/(54*unit)));
  offsetX=(map.w/2-x-.5)*unit*zoom;
  offsetY=(map.h/2-y-.5)*unit*zoom;
  draw();
};
$("#plus").onclick=()=>magnify(1.5);
$("#minus").onclick=()=>magnify(1/1.5);
canvas.onwheel=e=>{
  e.preventDefault();
  magnify(Math.exp(-e.deltaY*.002),e.offsetX,e.offsetY);
  inspect(e);
};
canvas.ondblclick=fit;
function inspect(e) {
  const x=Math.floor((e.offsetX-dx)/scale), y=Math.floor((e.offsetY-dy)/scale);
  $("output").textContent=x>=0&&x<map.w&&y>=0&&y<map.h?
    [x+", "+(map.h-1-y),...labels[y*map.w+x]].join(" · "):"";
}
canvas.onpointerdown=e=>{
  canvas.setPointerCapture(e.pointerId);
  drag=[e.clientX-offsetX,e.clientY-offsetY];
  inspect(e);
};
canvas.onpointerup=canvas.onpointercancel=()=>{drag=null;};
canvas.onpointermove=e=>{
  if (drag) {
    offsetX=e.clientX-drag[0];
    offsetY=e.clientY-drag[1];
    draw();
  }
  inspect(e);
};
canvas.onpointerleave=e=>{if (e.pointerType!=="touch") $("output").textContent="";};
choose(layouts.find(m=>m.name===location.hash.slice(1)) || layouts.find(m=>m.name==="sunwheel_gardens"));
new ResizeObserver(draw).observe(canvas);

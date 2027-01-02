// Networks and devices that are not there, for the check of the page and the
// picture of it: a live channel names other people's (docs/adr/0033-*).
// Evaluated in the page, it opens the tab on them and holds the server's own
// messages off. `__wifi.done()` lets them back.
//
// Every address is made up, and has the bit that says so. Names are what one
// might really be: 32 wide characters, markup, and none at all.
export const PLANT_WIFI = `(function(){
  const at=(n)=>'02:00:5e:00:00:'+n.toString(16).padStart(2,'0');
  const facts=(n)=>['20 MHz','102 ms','6 to 24 Mb/s','PT',String(n),'12%',
    String(900-40*n)];
  const net=(n,name,channel,security,level,more)=>Object.assign({address:at(n),
    name,named:true,channel,security,level_dbfs:level,seconds_ago:0,
    facts:facts(n)},more);
  const networks=[net(1,'planted-one',1,'WPA2',-61),
    net(2,'<img src=x onerror=window.__ran=1>"\\'&amp;',1,'open',-70),
    net(3,'planted-two',6,'WPA3',-38),
    net(4,'planted-two',6,'WPA3',-52),
    net(5,'\u7db2'.repeat(32),6,'WPA2 and WPA3',-66,{seconds_ago:3}),
    net(6,'hidden',6,'WPA2',-71,{named:false}),
    net(7,'W'.repeat(32),11,'WEP',-80,{seconds_ago:240}),
    net(8,'\\\\x1b[31mplanted\\\\x00',11,'WPA',-77),
    net(9,'planted-two',48,'WPA3',-58,{facts:['80 MHz'].concat(
      facts(9).slice(1))})];
  const dev=(n,network,more)=>Object.assign({address:at(64+n),random:true,
    network,sent:12*n,received:40*n,level_dbfs:-50-n,seconds_ago:n,asked:[]},
    more);
  const devices=[dev(1,at(3)),dev(2,at(3),{random:false}),
    dev(3,at(3),{sent:0,level_dbfs:null}),dev(4,at(1)),
    dev(5,'',{asked:['planted-home','W'.repeat(32)]}),dev(6,'')];
  const names=['management','control','data','header not read','check failed',
    'no frame found'];
  const handle=handleState, sent=[], send=ws.send, render=WifiView.render;
  ws.send=(line)=>{ sent.push(line); };
  handleState=()=>{};
  const before=activeView;
  selectView(WifiView,false);
  let number=0;
  const show=(more)=>WifiView.render({kind:'state',state:Object.assign({
    type:'wifi_state',scanning:false,can_move:true,can_save:true,channel:6,
    band:2,bands:[{band:2,name:'2.4 GHz'},{band:5,name:'5 GHz'}],
    channels:[1,2,3,4,5,6,7,8,9,10,11,12,13],
    note:'Listening to channel 6, 2437 MHz. The last scan heard 13 of 13 '
      +'channels.',warning:false,notice:'',full:'',
    use:'Channel 6 is busy 41% of the time',
    shares:[9.5,3.2,11.4,12.1,1.6,3.2].map((percent,i)=>({name:names[i],
      percent})),look:'802.11g at 24 Mb/s, 27 dB over the noise, -3.1 kHz off',
    funnel:['Looked at','Began as a frame does','Said its rate and length',
      'Of a newer format, not read','Check failed','Read'].map((name,i)=>
      ({name,count:[8123,5120,4980,1300,210,3470][i]})),
    fact_names:['Width','Beacon every','Basic rates','Country',
      'Devices, it says','Channel busy, it says','Frames heard'],
    network_count:networks.length,device_count:devices.length,networks,
    devices},more)});
  const kinds=[['beacon',at(3),'everyone','planted-two','6 Mb/s',312],
    ['acknowledgement','',at(65),'','24 Mb/s',14],
    ['data',at(65),at(3),'planted-two','54 Mb/s',1180],
    ['header not read','','','','802.11ax, 1840 us',0],
    ['probe request',at(69),'everyone',networks[1].name,'1 Mb/s',96],
    ['beacon',at(5),'everyone',networks[4].name,'1 Mb/s',280]];
  const row=(n)=>{ const k=kinds[n%kinds.length];
    return {number:n,time:12+n*0.0137,kind:k[0],from:k[1],to:k[2],name:k[3],
      rate:k[4],length:k[5],level_dbfs:-38-n%30,channel:6}; };
  const frames=(count)=>{ const rows=[];
    for(let i=0;i<count;i++) rows.unshift(row(++number));
    WifiView.render({kind:'state',state:{type:'wifi_log',
      log_note:number+' frames.',frames:rows}}); };
  const charts=()=>{ const x=[],y=[];
    for(let i=0;i<480;i++){ x.push(([-3,-1,1,3][i%4]+0.3*Math.sin(i*7))/3.16);
      y.push(([-3,-1,1,3][(i>>2)%4]+0.3*Math.cos(i*5))/3.16); }
    WifiView.render({kind:'wifi_scatter',x,y});
    WifiView.render({kind:'wifi_channel',data:Array.from({length:52},
      (_,i)=>-3+4*Math.sin(i/6))}); };
  show({}); frames(60);
  window.__wifi={sent,show,frames,charts,networks,devices,done(){
    selectView(before,false); handleState=handle; ws.send=send;
    subscribeToActiveView(); delete window.__wifi; }};
  return true; })()`;

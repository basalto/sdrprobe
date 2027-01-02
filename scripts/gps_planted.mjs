// A GPS that is not there, for the check of the page and the picture of it: no
// capture has one. Evaluated in the page, it opens the tab on six hours of made-up
// readings and holds the server's own messages off. `__gps.done()` lets them
// back. The position is a round place in the sea.
export const PLANT_GPS = `(function(){
  const n=360, col=(f)=>Array.from({length:n},(_,i)=>f(i));
  const age=col((i)=>(n-1-i)*60), fix=col((i)=>i<12||(i>200&&i<215)?0:1);
  const only=(f)=>col((i)=>fix[i]?f(i):null);
  const crystal=(i)=>-3.64-0.9*Math.exp(-i/40)+0.03*Math.sin(i*1.7);
  const ms=(i)=>0.6+0.5*Math.sin(i/30)+0.1*Math.sin(i*2.3);
  const row=(label,text,tone)=>({label,text,tone});
  const handle=handleState, sent=[], send=ws.send;
  ws.send=(line)=>{ sent.push(line); };
  handleState=()=>{};
  const tab=document.getElementById('tab-gps'), was=tab.hidden;
  tab.hidden=false;
  const before=activeView;
  selectView(GpsView,false);
  const show=(more)=>GpsView.render({kind:'state',state:Object.assign({
    type:'gps_state',advice:'',rows:[row('Fix','yes, for 2.4 h','good'),
      row('Satellites in use','9','plain'),row('HDOP','0.9','plain'),
      row('UTC','2027-01-02 12:34:56','plain'),row('Pulse','arriving','good'),
      row('Crystal','-3.64 ppm, slow','plain'),
      row('Correction in force','-3.64 ppm, 0.00 ppm off','good'),
      row('This computer','0.6 ms ahead of GPS','plain')],
    age,fix,satellites:col((i)=>fix[i]?8+Math.round(2*Math.sin(i/25)):0),
    hdop:only((i)=>1.1+0.3*Math.sin(i/19)),
    crystal_low:only((i)=>crystal(i)-0.03),
    crystal_high:only((i)=>crystal(i)+(i===150?0.6:0.03)),
    correction:col((i)=>i<60?0:-3.64),
    clock_low:only((i)=>ms(i)-0.05),clock_high:only((i)=>ms(i)+0.05)},more)});
  const place=(more)=>GpsView.render({kind:'state',state:Object.assign({
    type:'gps_position',known:true,latitude:-10.5,longitude:20.25,
    altitude_m:12,note:''},more)});
  show({});
  window.__gps={sent,show,place,done(){
    selectView(before,false); tab.hidden=was; handleState=handle;
    ws.send=send; subscribeToActiveView(); delete window.__gps; }};
  return true; })()`;

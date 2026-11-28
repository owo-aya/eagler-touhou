/* Eagler Touhou common/browser/direct-input-bridge.mjs
MIT License

Copyright (c) 2026 YomotsuHisami

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
*/
// Matches the optional same-origin carrier used by the Launcher. This only
// transports live input; the title still owns lifecycle and physical sampling.
const liveCommands=new Set(['keyboard','keyboard-clear','direct-touch','touch-controls','touch-cancel']);
export function createDirectInputBridge({protocol,game,epoch,origin,ready,dispatch}){
  if(typeof protocol!=='string'||!protocol||typeof game!=='string'||!game||
     !Number.isSafeInteger(epoch)||epoch<=0||typeof origin!=='string'||!origin||
     typeof ready!=='function'||typeof dispatch!=='function')throw Error('Invalid direct-input bridge identity');
  return Object.freeze({schema:'eagler-touhou/direct-input/1',protocol,game,epoch,origin,
    submit(message){
      if(!message||typeof message!=='object'||Array.isArray(message)||
         message.protocol!==protocol||message.game!==game||message.epoch!==epoch||
         message.request!==undefined||!liveCommands.has(message.command)||!ready())return false;
      // false must mean untouched. Exceptions and unknown acknowledgements
      // propagate; the Launcher must not retry a possibly consumed Bomb edge.
      const accepted=dispatch(message);
      if(accepted!==true&&accepted!==false)throw Error('Invalid direct-input dispatch acknowledgement');
      return accepted;
    }
  });
}

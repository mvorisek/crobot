import time

_global_ = globals()["_global_"]

# idf_alloc: 152448, idf_free: 85232, idf_min_alltime: 46812
# gc_alloc: 17616, gc_free: 85488




# import json
# print(json.dumps(_global_.deviceInfo.__dict__))



globals().setdefault("__mvorisek__nesting_counter__", [0])


# TODO does not work with int not list (esp32.idf_heap_info(esp32.HEAP_DATA))!
def dump(obj) -> None:
    print(f"* DUMP {type(obj).__name__}#{id(obj)}:")
    for attr in dir(obj):
        if not attr.startswith("__"): # skip built-in dunder methods
            print(f"{attr} = {getattr(obj, attr)}")
    print("*")

class ExecuteFxWithCaptureTermAndExceptionResult:
    returnValue: Any
    termOutput: str
    exception: BaseException | None = None

def executeFxWithCaptureTermAndException(fx, *args, **kwargs) -> ExecuteFxWithCaptureTermAndExceptionResult:
  res = ExecuteFxWithCaptureTermAndExceptionResult()
  try:
      res.returnValue = fx(*args, **kwargs)
  except BaseException as e:
      res.returnValue = None
    #  res.exception = e
      print("\n* Unhandled exception:")
      print(_global_.formatException(e))
      print(str(e))
      print("*")
  res.termOutput = ""
  return res

def executeFxWithRetry(fx, maxRetries, *args, **kwargs) -> Any:
    i = 0
    while True:
        try:
          return fx(*args, **kwargs)
        except BaseException:
          if i >= maxRetries:
            raise
        i += 1

import machine

import requests
def downloadScript():
    with requests.get(_global_.apiBaseUrl + '?action=get_latest_script', timeout=4) as resp:
        return resp.text

def uploadResult(v):
    with requests.post(_global_.apiBaseUrl + '?action=upload_latest_result', data=v, timeout=4) as resp:
        pass







_global_.dumpFreeMemory()



# main loop - download script and upload the result
if len(globals()["__mvorisek__nesting_counter__"]) <= 1:
    while True:
        globals()["__mvorisek__nesting_counter__"].append(0)
        try:
            print("d")
            
            
            res = executeFxWithCaptureTermAndException(downloadScript)
            if res.exception is not None:
                print("# download failed")
                continue
            code = res.returnValue
            
            res = executeFxWithCaptureTermAndException(exec, code)
            
            res = executeFxWithCaptureTermAndException(uploadResult, res.termOutput)
            if res.exception is not None:
                print("# upload failed")
                continue
            
            print('... main loop iteration (download script + upload result) completed ...')
        finally:
            del globals()["__mvorisek__nesting_counter__"][-1]
            globals()["__mvorisek__nesting_counter__"][-1] += 1
      



if True:
    i = 0
    while True:
        i += 1
        print("iter: " + str(i))
        _global_.dumpFreeMemory()

        print("d")
        
        
        res = executeFxWithCaptureTermAndException(downloadScript)
        if res.exception is not None:
            print("# download failed")
            continue
        code = res.returnValue
        
        # res = executeFxWithCaptureTermAndException(exec, code)
        
        res = executeFxWithCaptureTermAndException(uploadResult, code)
        if res.exception is not None:
            print("# upload failed")
            continue
        
        print('... main loop iteration (download script + upload result) completed ...')

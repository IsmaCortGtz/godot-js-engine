extends Node

var gd_value = 42

func gd_add(a, b):
	return a + b

func call_js_node(target):
	return target.js_multiply(6, 7)
